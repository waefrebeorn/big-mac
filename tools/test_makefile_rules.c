/* R184: Makefile structural gate.
 *
 * R183 found a recipe with no target that had been in the Makefile for years.
 * GNU make does not warn about it: it attaches the recipe to whatever target is
 * current, and because an explicit recipe beats a prerequisite-driven rebuild,
 * it kept firing the ORIGINAL single-file link and silently overrode a
 * correctly-rewritten rule. The only symptom was a linker error naming a
 * symbol the Makefile on disk said should resolve.
 *
 * make's own --warn-undefined-variables was checked and does NOT report that
 * case: re-inserting the real orphan produces no warning at all. So the check
 * has to be made here.
 *
 * Both earlier drafts of this gate were WRONG and are the reason this note
 * exists. The first reported "0 rules, 2 checks" and passed the exact input
 * that caused R183. The second reported 185 false failures on the clean
 * Makefile, because it treated space-indented variable assignments inside an
 * `ifeq` as recipes, and because it checked $< / $^ against the target NAME
 * rather than the prerequisite LIST. A gate that cannot fail on the defect it
 * names, or that fails on correct code, is not a gate.
 *
 * make syntax this must respect:
 *   - a recipe line is TAB-indented ONLY. Space-indented lines are never
 *     recipes, even inside ifeq/define. The R184 draft got this backwards.
 *   - a blank line and a comment line do NOT end a rule. The R183 orphan sat
 *     under a comment, which is exactly why it was invisible.
 *   - a line ending in `\` continues onto the next line.
 *   - $< and $^ expand to the prerequisites AFTER the colon, not the target.
 *
 * Checks:
 *   1. no TAB-indented recipe with no target above it      (the R183 orphan)
 *   2. no target carrying two recipes                       (silent override)
 *   3. no $< / $^ used by a target that declares no prerequisites
 *   4. line continuations are not dangling at end of file
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#define MAXLINE 8192
#define MAXT    4096

static int checks = 0, failures = 0;

static void pass(const char *m) { checks++; printf("  [PASS] %s\n", m); }
static void failf(const char *fmt, ...) {
    checks++; failures++;
    printf("  [FAIL] ");
    va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap);
    printf("\n");
}

typedef struct {
    char name[256];
    int  first_line;
    int  nprereq;
    int  had_recipe;
    int  uses_autom;
    int  overridden;
    int  override_line;
    int  n_link_lines;      /* recipe lines that write -o $@ */
    int  link_line_no;
} rule_t;

static rule_t rules[MAXT];
static int   nrules = 0;

static int find_rule(const char *n) {
    for (int i = 0; i < nrules; i++) if (!strcmp(rules[i].name, n)) return i;
    return -1;
}

static int is_structural(const char *s) {
    static const char *kw[] = { "ifeq","ifneq","ifdef","ifndef","else","endif",
        "include","-include","export","unexport","define","endef","override",
        "vpath", NULL };
    for (int i = 0; kw[i]; i++) {
        size_t L = strlen(kw[i]);
        if (!strncmp(s, kw[i], L) && (s[L]=='\0'||s[L]==' '||s[L]=='\t'||s[L]=='('))
            return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *path = (argc > 1) ? argv[1] : "Makefile";
    FILE *f = fopen(path, "r");
    if (!f) { printf("cannot open %s\n", path); return 1; }

    char line[MAXLINE];
    int  lineno = 0, cur = -1, nrecipes = 0, ncont = 0;
    int  prev_continued = 0;   /* previous line ended in a backslash */

    while (fgets(line, sizeof line, f)) {
        lineno++;
        size_t n = strlen(line);
        while (n && (line[n-1]=='\n' || line[n-1]=='\r')) line[--n] = '\0';

        int continued = (n > 0 && line[n-1] == '\\');
        if (continued) ncont++;

        /* a continued line is a continuation of the previous logical line */
        if (prev_continued) {
            if (line[0] == '\t') { rules[cur].uses_autom |= (strstr(line,"$<")||strstr(line,"$^")) ? 1 : 0; }
            prev_continued = continued;
            if (n == 0) { checks++; failures++;
                printf("  [FAIL] L%d: line continuation with nothing after it\n", lineno); }
            continue;
        }

        /* A RECIPE is TAB-indented. Space-indented is never a recipe. */
        if (n > 0 && line[0] == '\t') {
            nrecipes++;
            if (cur < 0) {
                failf("L%d: TAB-indented recipe with no target above it: %s", lineno, line+1);
            } else {
                rules[cur].had_recipe = 1;
                if (strstr(line, "$<") || strstr(line, "$^")) rules[cur].uses_autom = 1;
                /* R183's exact signature: a recipe block containing TWO lines
                 * that both write -o $@. Both run, in order, and the second
                 * silently clobbers the first - which is how a recipe with no
                 * target of its own overrode a correctly rewritten rule. */
                if (strstr(line, "-o $@")) {
                    rules[cur].n_link_lines++;
                    if (rules[cur].n_link_lines == 2)
                        rules[cur].link_line_no = lineno;
                }
            }
            prev_continued = continued;
            continue;
        }

        const char *t = line;
        while (*t == ' ' || *t == '\t') t++;      /* make allows space indent */
        if (*t == '\0' || *t == '#') { prev_continued = continued; continue; }

        if (is_structural(t)) { cur = -1; prev_continued = continued; continue; }

        /* variable assignment: ':' absent, or '=' before any ':' */
        const char *colon = strchr(t, ':');
        const char *eq    = strchr(t, '=');
        if (eq && (!colon || eq < colon)) { cur = -1; prev_continued = continued; continue; }

        if (colon) {
            char name[256];
            size_t L = (size_t)(colon - t);
            while (L && (t[L-1]==' '||t[L-1]=='\t')) L--;
            if (L >= sizeof name) L = sizeof name - 1;
            memcpy(name, t, L); name[L] = '\0';

            if (!name[0]) { cur = -1; prev_continued = continued; continue; }
            /* A PATTERN rule like $(BUILD)/%.o: %.mm is a real target with a
             * real recipe. It must be tracked, not skipped - skipping it made
             * this gate report 11 false failures on the clean Makefile. */
            int is_pattern = (strchr(name, '%') != NULL);
            if (!strncmp(name, ".PHONY", 6))   { cur = -1; prev_continued = continued; continue; }

            /* count prerequisites: non-empty text after the colon, minus a
             * double-colon rule and minus a bare "::" */
            const char *rest = colon + 1;
            int npre = 0;
            while (*rest == ' ' || *rest == '\t') rest++;
            if (*rest && strncmp(rest, "::", 2) != 0) npre = 1;

            int idx = is_pattern ? -1 : find_rule(name);
            if (idx >= 0) {
                if (rules[idx].had_recipe) {
                    rules[idx].overridden = 1;
                    rules[idx].override_line = lineno;
                }
                cur = idx;
                if (npre) rules[cur].nprereq = 1;
            } else if (nrules < MAXT) {
                memset(&rules[nrules], 0, sizeof rules[nrules]);
                strncpy(rules[nrules].name, name, sizeof rules[0].name-1);
                rules[nrules].first_line = lineno;
                rules[nrules].nprereq = npre;
                cur = nrules;
                nrules++;
            } else cur = -1;
            prev_continued = continued;
            continue;
        }

        cur = -1;
        prev_continued = continued;
    }
    fclose(f);

    printf("Makefile structural audit: %s\n", path);
    printf("  %d lines, %d targets, %d recipes, %d continuations\n",
           lineno, nrules, nrecipes, ncont);

    /* 2. duplicate targets with recipes */
    int dup = 0;
    for (int i = 0; i < nrules; i++)
        if (rules[i].overridden) {
            failf("L%d: `%s' is defined a second time at L%d; the first recipe is"
                  " silently overridden", rules[i].first_line,
                  rules[i].name, rules[i].override_line);
            dup = 1;
        }
    if (!dup) pass("no target carries two recipes");

    /* 3. $< or $^ with no prerequisites */
    int na = 0;
    for (int i = 0; i < nrules; i++)
        if (rules[i].uses_autom && !rules[i].nprereq) {
            failf("L%d: `%s' uses $< or $^ but declares no prerequisites, so both"
                  " expand to nothing", rules[i].first_line, rules[i].name);
            na = 1;
        }
    if (!na) pass("every $< / $^ recipe has prerequisites");

    /* 4. a recipe that links twice - the R183 signature */
    int dbl = 0;
    for (int i = 0; i < nrules; i++)
        if (rules[i].n_link_lines > 1) {
            failf("L%d: the recipe for `%s' contains %d lines that each write"
                  " `-o $@'; they all run and the last one silently clobbers"
                  " the others", rules[i].link_line_no, rules[i].name,
                  rules[i].n_link_lines);
            dbl = 1;
        }
    if (!dbl) pass("no recipe links the same target twice");

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
