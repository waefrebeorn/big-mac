# Big Mac as a .WET applet: build and run the headless harness.
#
# WET (.WET framework) and Wua (slerm-Lua) are the applet framework and the
# script substrate.  For a reproducible build, vendor WET as a submodule at
# third_party/WET and point WET_DIR there; the default points at the reference
# clone used while developing this applet.
#
# The two Wua fixes this needs (label before a declaration in wb_lv_bc.c, and
# <direct.h>/<errno.h> portability in wb_lv_host.c) live in the reference
# clone; upstream Wua needs the same two hunks to build on macOS.

WET_DIR ?= ../../../../code-vault/WET
CC      ?= clang
CFLAGS  ?= -O2 -g -std=c11 -D_POSIX_C_SOURCE=200809L -Wall

WET_INC := -I$(WET_DIR) -I$(WET_DIR)/hosted \
           -I$(WET_DIR)/externals/wua/src \
           -I$(WET_DIR)/externals/wua/thirdparty/wubuhive/include

FRAMEWORK := wet_widget.c wet_theme.c wet_textmetrics.c wet_layout.c \
             wet_layout_stack.c wet_layout_dock.c wet_layout_canvas.c \
             wet_layout_grid.c wet_layout_common.c wet_render.c \
             wet_controls.c wet_controls_label.c wet_controls_button.c \
             wet_controls_textbox.c wet_controls_checkbox.c \
             wet_controls_listbox.c wet_controls_listview.c \
             wet_controls_progress.c wet_controls_slider.c \
             wet_controls_separator.c wet_controls_groupbox.c \
             wet_controls_image.c wet_serialize.c wet_app.c wet_input.c \
             wet_backend_vbe.c

WUA_SRCS := externals/wua/src/wb_lv_arena.c externals/wua/src/wb_lv_bc.c \
            externals/wua/src/wb_lv_coro.c externals/wua/src/wb_lv_eval.c \
            externals/wua/src/wb_lv_host.c externals/wua/src/wb_lv_lex.c \
            externals/wua/src/wb_lv_parse.c externals/wua/src/wb_lv_stdlib.c \
            externals/wua/src/wb_lv_string.c externals/wua/src/wb_lv_value.c \
            externals/wua/thirdparty/wubuhive/src/wb_budget.c

SOURCES := ../../tools/wb_applet_host.c $(WET_DIR)/wet_wua.c $(addprefix $(WET_DIR)/,$(FRAMEWORK)) \
           $(addprefix $(WET_DIR)/,$(WUA_SRCS)) $(WET_DIR)/hosted/vbe_fb.c

build/wb_applet_host: $(SOURCES) | build
	$(CC) $(CFLAGS) $(WET_INC) $(SOURCES) -lm -o $@

build:
	mkdir -p build

test: build/wb_applet_host
	./build/wb_applet_host bigmac.wet

clean:
	rm -rf build