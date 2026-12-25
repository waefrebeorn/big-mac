# Big Mac DAW — build system
# C11, zero-third-party except vendored SDL2 (for portable windowing/audio).
#
# SDL2 is vendored at third_party/SDL2-2.32.10/ (built as static lib). We link
# directly against build/.libs/libSDL2.a and the in-tree include dir — no system
# install, no Homebrew, fully self-contained and portable.

CC       := clang
CXX      := clang++
# R074 hop 148 (G-SF097): deterministic float policy — no fast-math,
# no FMA contraction; renders are bit-reproducible on this machine.
# R181: SAN=address builds everything instrumented into a SEPARATE tree, so the
# normal build is never touched. A gate that checks decoded VALUES cannot see a
# buffer-size error - that is exactly why mutant M2 (malloc half, fill all)
# survived. ASan is the tool for that class and it was previously unavailable:
# there was no way to build a gate under it, only to hand-assemble 293 objects.
#
#   make SAN=address build/wb_asan_test_wav_loader
#
# Note the tree is BUILD, not build/, so a sanitized object can never be linked
# into a shipped binary by accident.
BUILD ?= build
BUILD ?= build
ifeq ($(SAN),address)
  SAN_FLAGS := -fsanitize=address -fno-omit-frame-pointer -g
  CFLAGS   := -std=c11 -O1 -Wall -Wextra -g -D_THREAD_SAFE -MMD -MP $(SAN_FLAGS)
  CXXFLAGS := -std=c++17 -O1 -Wall -Wextra -g -D_THREAD_SAFE -MMD -MP $(SAN_FLAGS)
  BUILD    := /tmp/wbasan
  LINK_EXTRA := $(SAN_FLAGS) -fobjc-arc
  LINKER   := clang++
else
  SAN_FLAGS :=
  LINK_EXTRA :=
  LINKER   := $(CXX)
  CFLAGS   := -std=c11 -O2 -ffp-contract=off -Wall -Wextra -g -D_THREAD_SAFE -msse2 -MMD -MP
  CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -g -D_THREAD_SAFE -MMD -MP
endif

CFLAGS_0 := -std=c11 -O2 -ffp-contract=off -Wall -Wextra -g -D_THREAD_SAFE -msse2 -MMD -MP
CXXFLAGS_0 := -std=c++17 -O2 -Wall -Wextra -g -D_THREAD_SAFE -MMD -MP
INC      := -Iinclude -Iinclude/wbus -Itools -Ithird_party/SDL2-2.32.10/include \
           -Ithird_party/openfx/include \
           -Ithird_party/vst3sdk \
           -Ithird_party/vst3sdk/pluginterfaces \
           -Ithird_party/vst3sdk/pluginterfaces/base \
           -Ithird_party/vst3sdk/pluginterfaces/vst \
           -Ithird_party/vst3sdk/public.sdk/source/vst/hosting \
           -I/Users/waefrebeorn/homebrew/include
LIBS     := third_party/SDL2-2.32.10/build/.libs/libSDL2.a \
            -lm -lobjc -lz -llzma -lbz2 -liconv \
            -Wl,-framework,CoreAudio -Wl,-framework,AudioToolbox \
            -Wl,-weak_framework,CoreHaptics -Wl,-weak_framework,GameController \
            -Wl,-framework,ForceFeedback -Wl,-framework,CoreVideo \
            -Wl,-framework,Cocoa -Wl,-framework,Carbon -Wl,-framework,IOKit \
            -Wl,-weak_framework,QuartzCore -Wl,-framework,Metal -Wl,-framework,MetalKit -Wl,-framework,CoreMIDI -Wl,-framework,CoreFoundation \
            -framework VideoToolbox -framework CoreFoundation -framework CoreMedia -framework CoreServices -framework Security -framework CoreGraphics \
            -L/Users/waefrebeorn/homebrew/lib -lavformat -lavcodec -lswscale -lavutil -lswresample -lcurl

# Core engine objects
CORE_SRCS := src/wb_core.c src/wb_transport.c src/wb_cmd.c src/wb_session.c src/wb_time_sig.c \
             src/wb_project.c \
             src/wb_dsp.c src/wb_osc.c src/wb_env.c src/wb_filter.c \
             src/wb_comp.c src/wb_reverb.c src/wb_delay.c src/wb_synth.c \
             src/wb_sampler.c src/wb_wav.c src/wb_backend.c src/wb_bg_render.c \
             src/wb_tuner.c src/wb_ui_font.c src/wb_midi_coremidi.c src/wb_clap.c \
             src/wb_session_file.c src/wb_unit.c src/wb_fm.c src/wb_fm_g2.c src/wb_fm_g3.c src/wb_synth_simd.c src/wb_drum_simd.c src/wb_granular.c src/wb_formant.c src/wb_bleep.c src/wb_kaleidoscope.c src/wb_chromakey.c src/wb_datamosh.c src/wb_audio_color.c src/wb_wah.c src/wb_char2d.c src/wb_vfx.c src/wb_vfx_node.c src/wb_light2d.c src/wb_video_edit.c src/wb_video_node.c src/wb_ytp.c src/wb_ytpmv_composite.c src/wb_keys.c src/wb_drums.c \
             src/wb_chorus.c src/wb_eq.c src/wb_automation.c src/wb_recorder.c src/wb_undo.c src/wb_unit_clap.c src/wb_midifx.c src/wb_midi_remote.c src/wb_sat_simd.c src/wb_gate.c src/wb_multiband.c src/wb_captions.c src/wb_stt_caption.c src/wb_video.c src/wb_voice_polish.c src/wb_voice_isolate.c src/wb_fft.c src/wb_param_track.c src/wb_compositor.c src/wb_compositor_pro.c src/wb_compositor_encode.c src/wb_ytpmv_lipsync.c src/wb_transcript.c src/wb_subtitle_translate.c src/wb_ofx.c src/wb_ofx_plugin_builtin.c src/wb_agent.c src/wb_text_based_edit.c src/wb_tts.c src/wb_hpss.c src/wb_workspace.c src/wb_clip_edit.c src/wb_cgi.c src/wb_agi.c src/wb_rast.c src/wb_mesh.c src/wb_anim.c src/wb_bvh.c src/wb_mod.c src/wb_gltf.c src/wb_assets.c src/wb_cgiexport.c src/wb_shadowbin.c src/wb_duck.c src/wb_delivery.c src/wb_perf.c src/wb_perfclip.c src/wb_wavcache.c src/wb_import.c src/wb_capture.c src/wb_export_job.c src/wb_precision.c src/wb_lufs.c src/wb_ai_mix.c src/wb_input.c src/wb_limiter.c src/wb_master_adv.c src/wb_mastering_pro.c src/wb_cgi_react.c src/wb_cgi_bands.c src/wb_timestretch.c src/wb_smf.c src/wb_sf2.c src/wb_bitcrush.c src/wb_sfx.c src/wb_waveview.c src/wb_scenedesc.c src/wb_pattern.c src/wb_tga.c src/wb_csg.c src/wb_graphio.c src/wb_conv.c src/wb_biquad_cascade_simd.c src/wb_comp_simd.c src/wb_mix_simd.c src/wb_stereo.c src/wb_yin.c src/wb_tempo_detect.c src/wb_phaser.c src/wb_pitch_correct.c src/wb_ladder.c src/wb_drum_machine.c src/wb_drum_rack.c src/wb_fuzz.c src/wb_karplus.c src/wb_macro_rack.c src/wb_bass_boost.c src/wb_meme_sounds.c src/wb_beat_sync.c src/wb_auto_captions.c src/wb_chroma_key.c src/wb_stutter.c src/wb_transitions.c src/wb_transitions_pro.c src/wb_ftz.c src/wb_sidechain.c src/wb_pitch_bend.c src/wb_audio_reactive.c src/wb_audio_reactive_node.c src/wb_video_fx_pro.c src/wb_lut_node.c src/wb_motion_overlay.c src/wb_motion_blur.c src/wb_mesh_warp.c src/wb_tape_stop.c src/wb_spectrum.c src/wb_beat_slicer.c src/wb_parallel_comp.c src/wb_lfo_sidechain.c src/wb_deep_fry.c src/wb_vhs_effect.c src/wb_lyric_video.c src/wb_speed_ramp.c src/wb_transient_shaper.c src/wb_deesser.c src/wb_exciter.c src/wb_text_animate.c src/wb_text_edit.c src/wb_particle.c src/wb_particle_gpu.c src/wb_true_peak.c src/wb_dynamic_eq.c src/wb_stereo_image.c src/wb_mod_matrix.c src/wb_stabilize.c src/wb_stabilize2.c src/wb_chord_detect.c src/wb_audio_to_midi.c src/wb_cloud.c src/wb_cloud_collab.c src/wb_chord_ai.c src/wb_arrange_ai.c src/wb_arpeggiator.c src/wb_quantize.c src/wb_restore.c src/wb_freeze.c src/wb_spectral_edit.c src/wb_vocal_remove.c src/wb_midi_humanize.c src/wb_color_grading.c src/wb_comping.c src/wb_vca.c src/wb_mastering_chain.c src/wb_stem_export.c src/wb_reaction.c src/wb_keyframes.c src/wb_scene_detect.c src/wb_lut.c src/wb_motion_track.c src/wb_text_templates.c src/wb_surround.c src/wb_export_queue.c src/wb_midi_chordgen.c src/wb_proxy.c src/wb_midi_scale.c src/wb_midi_generators.c src/wb_melody_ai.c src/wb_aaf_export.c src/wb_track_folder.c src/wb_warp.c src/wb_vocal_synth.c src/wb_project_templates.c src/wb_wavetable.c src/wb_spatial_audio.c src/wb_linked_tracks.c src/wb_stem_split.c src/wb_autoreframe.c src/wb_dynamics_adv.c src/wb_lottie.c src/wb_sonogram.c src/wb_score.c src/wb_session_view.c src/wb_spectral_fx.c src/wb_edit.c src/wb_edit_serialize.c src/wb_edit_undo.c src/wb_multicam.c src/wb_audio_fx.c src/wb_audio_mixer.c src/wb_audio_mix.c src/wb_audio_mux.c src/wb_noise_gate.c src/wb_gif_export.c src/wb_composite_ext.c src/wb_shape_node.c src/wb_mask_node.c src/wb_text_animator.c src/wb_expressions.c src/wb_screen_record.c src/wb_null_object.c src/wb_3d_camera.c src/wb_realtime_preview.c src/wb_dvd_author.c src/wb_hdr_preview.c src/wb_youtube_upload.c src/wb_svg_import.c src/wb_sdl_preview.c src/wb_vst3_editor.c src/wb_ffmpeg_filters.c src/wb_chromakey_engine.c src/wb_ytp_fx.c src/wb_ytpmv.c src/wb_dark_arts.c src/wb_ytp_combo.c src/wb_ytp_remaining.c src/wb_ytpmv_sync.c src/wb_vgm.c src/wb_ytpmv_machine.c src/wb_3d_overlay.c src/wb_ytp_video_fx.c src/wb_ytpmv_renderer.c src/wb_ytp_glitch.c src/wb_sampler_inst.c src/wb_composition.c src/wb_ytpmv_prod.c src/wb_prod_project.c src/wb_matte_fx.c src/wb_beat_grid.c src/wb_melody_follow.c src/wb_phoneme_seg.c src/wb_ytpmv_engine.c src/wb_ytpmv_vfx.c src/wb_ytpmv_multi.c src/wb_ytpmv_vfx_pipeline.c src/wb_ytpmv_library.c src/wb_ytpmv_trigger.c src/wb_pitch_shift.c src/wb_ytpmv_audio.c src/wb_ytpmv_project.c src/wb_beatgrid.c src/wb_param.c src/wb_toolpath.c src/wb_samplelib.c src/wbus_ytpmv_audio.c src/wbus_ytpmv_beatmap.c src/wbus_ytpmv_scheduler.c src/wbus_wet_blend.c
CXX_SRCS := src/wb_vst3_host.cpp \
             third_party/vst3sdk/public.sdk/source/vst/hosting/module.cpp \
             third_party/vst3sdk/public.sdk/source/vst/hosting/processdata.cpp \
             third_party/vst3sdk/public.sdk/source/vst/hosting/parameterchanges.cpp \
             third_party/vst3sdk/public.sdk/source/vst/utility/stringconvert.cpp \
             third_party/vst3sdk/public.sdk/source/common/commonstringconvert.cpp \
             third_party/vst3sdk/pluginterfaces/base/funknown.cpp \
             third_party/vst3sdk/pluginterfaces/base/coreiids.cpp \
             third_party/vst3sdk/pluginterfaces/base/ustring.cpp \
             third_party/vst3sdk/public.sdk/source/vst/vstinitiids.cpp
MM_OBJS := $(BUILD)/third_party/vst3sdk/public.sdk/source/vst/hosting/module_mac.mm.o \
           $(BUILD)/src/wb_compositor_metal.mm.o
CORE_OBJS := $(CORE_SRCS:%.c=$(BUILD)/%.o)
CORE_OBJS += $(CXX_SRCS:%.cpp=$(BUILD)/%.o)
CORE_OBJS += $(MM_OBJS)

# ---- targets -------------------------------------------------------------

all: build/wb_daw build/wb_render build/wb_selftest build/wb_test_clap build/test-clap/bigmac-test.clap build/wb_sample_seg build/wb_sample_slice build/wb_bpm_detect build/wb_test_mesh

# Objective-C++ (Metal compositor, VST3 module). -fobjc-arc is REQUIRED by
# module_mac.mm - it #errors without it, which is how R181's first ASan
# attempt died.
$(BUILD)/%.o: %.mm
	@mkdir -p $(dir $@)
	$(CXX) -x objective-c++ -fobjc-arc $(CXXFLAGS) $(INC) -c $< -o $@

# The stock tree has an EXPLICIT rule for these two .mm objects. A pattern rule
# is not consulted for a target that already has one, so under SAN=address the
# sanitized object had no rule at all and make stopped. Give it one that
# follows $(BUILD).
$(BUILD)/third_party/vst3sdk/public.sdk/source/vst/hosting/module_mac.mm.o: third_party/vst3sdk/public.sdk/source/vst/hosting/module_mac.mm
	@mkdir -p $(dir $@)
	$(CXX) -x objective-c++ -fobjc-arc $(CXXFLAGS) $(INC) -c $< -o $@

$(BUILD)/src/wb_compositor_metal.mm.o: src/wb_compositor_metal.mm
	@mkdir -p $(dir $@)
	$(CXX) -x objective-c++ -fobjc-arc $(CXXFLAGS) $(INC) -c $< -o $@

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -c $< -o $@

$(BUILD)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INC) -c $< -o $@

build/third_party/vst3sdk/public.sdk/source/vst/hosting/module_mac.mm.o: third_party/vst3sdk/public.sdk/source/vst/hosting/module_mac.mm
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -fobjc-arc $(INC) -c $< -o $@

build/%.o: %.mm
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -fobjc-arc $(INC) -c $< -o $@

# Metal compositor: double-extension .mm.o needs explicit rule
build/src/wb_compositor_metal.mm.o: src/wb_compositor_metal.mm
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -fobjc-arc $(INC) -c $< -o $@

# Pre-compile Metal shaders into a metallib for faster load
build/metal_shaders.metallib: shaders/metal_shaders.metal
	@mkdir -p $(dir $@)
	xcrun -sdk macosx metal -c $< -o build/metal_shaders.air
	xcrun -sdk macosx metallib build/metal_shaders.air -o $@

build/wb_daw: build/tools/wb_daw.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ $(LIBS)

build/wb_render: build/tools/wb_render.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ $(LIBS)

build/wb_ytpmv_composite: build/tools/wb_ytpmv_composite.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ $(LIBS)

build/wb_selftest: build/tools/wb_selftest.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ $(LIBS)

# ---- CLAP host + test plugin --------------------------------------------

# Minimal test CLAP plugin dylib (compiled without engine headers)
build/test-clap/bigmac-test.clap: tests/test_clap_plugin.c
	@mkdir -p $(dir $@)
	$(CC) -shared -fPIC -O1 -o $@ $<

# CLAP host test executable (links full engine)
build/wb_test_clap: build/tools/test_clap.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm -lobjc $(LIBS)

test_clap: build/test-clap/bigmac-test.clap build/wb_test_clap
	./build/wb_test_clap build/test-clap

# ---- background render test -------------------------------------------
build/wb_test_bg_render: tests/test_bg_render.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) -lm $(LIBS) -pthread

test_bg_render: build/wb_test_bg_render
	./build/wb_test_bg_render

# ---- tests (the gate) ----------------------------------------------------

test: build/wb_selftest
	./build/wb_selftest

test_launchpad_mk2: build/wb_test_launchpad_mk2
	./build/wb_test_launchpad_mk2

# ---- mk2 driver test ----------------------------------------------------

build/wb_test_launchpad_mk2: tests/test_launchpad_mk2.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm -lobjc -Wl,-framework,CoreMIDI -Wl,-framework,CoreFoundation $(LIBS)

build/wb_test_time_sig: tests/test_time_sig.c $(CORE_OBJS)
	$(CC) $(CFLAGS) $(INC) -c tests/test_time_sig.c -o build/test_time_sig.o
	$(CXX) $(CXXFLAGS) $(INC) -o $@ build/test_time_sig.o $(CORE_OBJS) -lm $(LIBS)

test_time_sig: build/wb_test_time_sig
	./build/wb_test_time_sig

# ---- tempo detection test (standalone: only needs wb_tempo_detect.o) -------

build/wb_test_tempo_detect: tests/test_tempo_detect.c build/src/wb_tempo_detect.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_tempo_detect.c build/src/wb_tempo_detect.o -lm

test_tempo_detect: build/wb_test_tempo_detect
	./build/wb_test_tempo_detect

# ---- misc -----------------------------------------------------------------

clean:
	rm -rf build

.PHONY: all clean test test_transport test-clap test_subtitle_translate CC CFLAGS CORE_OBJS CORE_SRCS CXX CXXFLAGS CXX_SRCS INC LIBS MM_OBJS analyze analyze_sections clean mk_burn mk_podcast mk_smb_ytpmv mk_srt mk_ytp mk_ytpmv mk_ytpmv_bigmac mk_ytpmv_bigmac2 mk_ytpmv_chromatic mk_ytpmv_depot mk_ytpmv_e2e mk_ytpmv_ffmpeg mk_ytpmv_full mk_ytpmv_pro mk_ytpmv_real mk_ytpmv_sampler mk_ytpmv_v2 mk_ytpmv_v2_spongebob sdl_preview test test_3d_camera test_3d_edit test_3d_overlay test_aaf_export test_agent test_agent_cgi test_ai_mix test_analysis test_anim test_anim2 test_arrange_ai test_assets test_atmos test_audio_color test_audio_to_midi test_autoreframe test_beat_grid test_bg_render test_biquad_cascade test_bleep test_bvh test_captions test_cgi_agi test_cgiexport test_chord_ai test_chromakey test_clap test_clip_edit test_cloud test_cloud_collab test_color_grading test_comp_simd test_composition test_compositor test_compositor_pro test_conv test_datamosh test_delivery test_drum_machine test_drum_rack test_drum_timing test_dsp_simd_timing test_duck test_dvd_author test_dvd_vm test_dynamics_adv test_edit test_export test_export_e2e test_export_mv test_export_queue test_expression test_expressions test_fcpxml test_ffmpeg_filters test_formant test_fuzz test_g1 test_gltf test_granular test_hdr_preview test_hpss test_kaleidoscope test_karplus test_ladder test_launchpad_mk2 test_linked_tracks test_lottie test_loudness_meter test_macro_rack test_mask_node test_master_adv test_mastering_pro test_matte_fx test_melody_ai test_melody_follow test_mesh test_mesh_warp test_metal test_midi_generators test_midi_remote test_midi_scale test_mix_simd test_mod test_mod_matrix test_motion_blur test_mpe test_mv test_null_object test_ofx test_particle_gpu test_pdc test_perf test_perf_export test_perf_freeze test_perfclip test_phaser test_pitch_correct test_podcast test_procedural test_project_templates test_rast test_realtime_preview test_restoration test_sampler_inst test_sat_simd test_score test_screen_record test_session_view test_shadowbin test_sonogram test_spatial_audio test_spectral_edit test_spectral_fx test_stabilize2 test_stem_split test_stereo test_stt_caption test_subtitle_translate test_surround test_svg_import test_synth_timing test_tempo_detect test_text_animator test_text_based_edit test_text_edit test_thumbnail test_time_sig test_track_folder test_transcript test_transitions_pro test_tts test_vgm test_video test_video_fx_pro test_video_node test_video_tools test_vocal_synth test_voice_isolate test_voice_polish test_wah test_warp test_wavcache test_wavetable test_workspace test_yin test_youtube_upload test_ytp_combo test_ytp_fx test_ytp_glitch test_ytp_remaining test_ytp_video_fx test_ytpmv_composite test_ytpmv_darkarts test_ytpmv_library test_ytpmv_lipsync test_ytpmv_machine test_ytpmv_multi test_ytpmv_prod test_ytpmv_renderer test_ytpmv_sync test_ytpmv_vfx tts-voice ytp_director_test test_yin_confidence test_beatgrid beat_probe cut_check analyze_clip \ \
	test_wet_blend_nofork \
	test_wet_blend_nofork_asan \
	test_makefile_rules \
	test_sample_slice \
	test_stereo_isolation \
	test_unit_params

build/wb_test_video: build/tools/test_video.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

build/wb_test_export_e2e: build/tools/test_export_e2e.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_video: build/wb_test_video
	./build/wb_test_video

build/wb_test_video_node: build/tools/test_video_node.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_video_node: build/wb_test_video_node
	./build/wb_test_video_node

build/wb_test_toolpath: build/tools/test_toolpath.o build/src/wb_toolpath.o
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm

test_toolpath: build/wb_test_toolpath
	./build/wb_test_toolpath

build/wb_test_samplelib: build/tools/test_samplelib.o build/src/wb_samplelib.o build/src/wb_toolpath.o
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm

test_samplelib: build/wb_test_samplelib
	./build/wb_test_samplelib

build/wb_test_compositor_encode: build/tools/test_compositor_encode.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_compositor_encode: build/wb_test_compositor_encode
	./build/wb_test_compositor_encode

build/wb_test_ytpmv_audio: build/tools/test_ytpmv_audio.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_ytpmv_audio: build/wb_test_ytpmv_audio
	./build/wb_test_ytpmv_audio

# The join gate drives the real renderer, so it depends on that binary.
build/wb_test_ytpmv_join: build/tools/test_ytpmv_join.o build/wb_ytpmv_render $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ build/tools/test_ytpmv_join.o $(CORE_OBJS) -lm $(LIBS)

test_ytpmv_join: build/wb_ytpmv_render build/wb_test_ytpmv_join
	./build/wb_test_ytpmv_join

# R174: the beat grid. Self-provisioning - it synthesises its own click tracks,
# so it needs no assets and no sibling gate's fixtures.
build/wb_test_ytpmv_beatmap: build/tools/test_ytpmv_beatmap.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_ytpmv_beatmap: build/wb_test_ytpmv_beatmap
	./build/wb_test_ytpmv_beatmap

# R175: the tempo callers actually receive. Self-provisioning click grooves.
build/wb_test_ytpmv_tempo: build/tools/test_ytpmv_tempo.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_ytpmv_tempo: build/wb_test_ytpmv_tempo
	./build/wb_test_ytpmv_tempo

# R176: the cut scheduler. Self-provisioning - builds its own click track and
# its own syllable list from the shape mk_ytpmv actually produces.
build/wb_test_ytpmv_scheduler: build/tools/test_ytpmv_scheduler.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_ytpmv_scheduler: build/wb_test_ytpmv_scheduler
	./build/wb_test_ytpmv_scheduler

# R177: the wet-blend stack overflow. Asserts on a FINITE RENDER, not on the
# implementation, so it fails for any of the six sites.
build/wb_test_wet_blend: build/tools/test_wet_blend.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS) -lpthread

test_wet_blend: build/wb_test_wet_blend
	./build/wb_test_wet_blend

# ---- R185: the same gate WITHOUT the fork workaround ----
# R177 forked because a stack overflow killed the process. R181 built
# `make SAN=address`, which reports the overrun before it happens. If the
# mutants are still caught here, the fork was a workaround for a missing
# instrument.
build/wb_test_wet_blend_nofork: build/tools/test_wet_blend_nofork.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_wet_blend_nofork: build/wb_test_wet_blend_nofork
	./build/wb_test_wet_blend_nofork

$(BUILD)/wb_asan_test_wet_blend_nofork: $(BUILD)/tools/test_wet_blend_nofork.o $(CORE_OBJS)
	$(LINKER) $(CXXFLAGS) $(INC) -o $@ $^ $(LIBS) $(LINK_EXTRA) -lpthread

wb_asan_test_wet_blend_nofork: $(BUILD)/wb_asan_test_wet_blend_nofork

# R185: the parent expands $(BUILD) to `build` because SAN is unset HERE, but
# the sub-make sets SAN=address and therefore BUILD=/tmp/wbasan. So the goal is
# passed WITHOUT the parent's prefix and the binary is invoked at the
# sanitized path. Passing $(BUILD)/... expands to the wrong tree - R185 hit
# this twice, exactly the trap R183's orphan recipe set.
test_wet_blend_nofork_asan:
	$(MAKE) --no-print-directory SAN=address wb_asan_test_wet_blend_nofork
	ASAN_OPTIONS=detect_leaks=0 /tmp/wbasan/wb_asan_test_wet_blend_nofork

# R178: the seam between an analysis and the renderer that consumes it.
# Self-provisioning - builds its own click track.
build/wb_test_ytpmv_emit: build/tools/test_ytpmv_emit.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_ytpmv_emit: build/wb_test_ytpmv_emit
	./build/wb_test_ytpmv_emit

# R180: the one WAV reader. Self-provisioning - writes its own fixtures.
build/wb_test_wav_loader: build/tools/test_wav_loader.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_wav_loader: build/wb_test_wav_loader
	./build/wb_test_wav_loader

# ---- R186: sample-slicer gate ----
build/wb_test_sample_slice: build/tools/test_sample_slice.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_sample_slice: build/wb_test_sample_slice build/wb_sample_slice
	./build/wb_test_sample_slice

# ---- R192: unit parameter framework gate ----
build/wb_test_unit_params: build/tools/test_unit_params.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_unit_params: build/wb_test_unit_params
	./build/wb_test_unit_params

# ---- R190: stereo crossover isolation gate ----
# R190 found ONE lr4_split per frequency shared by L and R, and
# lr4_biquad_tick() mutates its state in place, so the right channel reached
# the left filter. Measured 33% degradation. See docs/R190-stereo-crossover-state.md.
build/wb_test_stereo_isolation: build/tools/test_stereo_isolation.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_stereo_isolation: build/wb_test_stereo_isolation
	./build/wb_test_stereo_isolation

# ---- R184: Makefile structural gate ----
# R183 found a recipe with no target that silently overrode a correct rule for
# years. make's own --warn-undefined-variables does NOT report that case
# (verified), so this gate exists to catch it.
build/wb_test_makefile_rules: build/tools/test_makefile_rules.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_makefile_rules: build/wb_test_makefile_rules
	./build/wb_test_makefile_rules Makefile

# R202: the suite's own gate discovery. test_makefile_rules checks the
# Makefile's structure; this checks that wb_suite.sh actually finds every gate
# in it exactly once. The awk state machine that did the discovery reset its
# current target only on a line beginning "test_", so 192 names came out for
# 179 gates - test_g1 eleven times - and 13 of the suite's runs were repeats
# of a gate already run.
# This target is deliberately NOT discovered by that awk (it has no ./build/
# invocation), so wb_suite.sh runs it explicitly.
test_suite_discovery:
	@bash tests/test_suite_discovery.sh

# R205: a type name must mean one thing across the tree. src/wb_sampler_inst.c
# had a private wb_piano_note whose `length` and `velocity` were swapped
# relative to the public header - same size, no diagnostic, and
# wb_stutter_apply read the wrong field for every caller. The scan reports
# which colliding names are already wrong (14 unrelated, 5 drifted at the time
# of writing) so they can be fixed one at a time rather than all at once.
# Exits 1 while any remain, which is the intended pressure.
type_collisions:
	@python3 tests/mut/audit_type_collisions.py

# R181: the same gate under AddressSanitizer, for the defects a value check
# cannot see. Built in a separate tree so a sanitized object can never reach a
# shipped binary. See the SAN=address hook at the top of this file.
$(BUILD)/wb_asan_test_wav_loader: $(BUILD)/tools/test_wav_loader.o $(CORE_OBJS)
	$(LINKER) $(CXXFLAGS) $(INC) -o $@ $^ $(LIBS) $(LINK_EXTRA) -lpthread

# SAN_DIR is fixed rather than $(BUILD): the sub-make sets BUILD=/tmp/wbasan,
# and letting the parent expand $(BUILD) would pass its own build/ as a goal.
SAN_DIR := /tmp/wbasan

test_wav_loader_asan:
	$(MAKE) SAN=address $(SAN_DIR)/wb_asan_test_wav_loader
	$(SAN_DIR)/wb_asan_test_wav_loader

# R171 layer probe: decode one frame straight from the decoder, as the
# reference the compositor layers are compared against.
build/wb_probe_l1: build/tools/probe_l1.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

probe_l1: build/wb_probe_l1
	./build/wb_probe_l1 "$${CLIP:?set CLIP=/path/to/clip.mp4}" "$${SEEK:-0.3}"

# R171 layer probe: the same frame pulled through the compositor SOURCE NODE,
# with no composite/encode stage above it.
build/wb_probe_l2: build/tools/probe_l2.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

probe_l2: build/wb_probe_l2
	./build/wb_probe_l2 "$${CLIP:?set CLIP=/path/to/clip.mp4}" "$${SEEK:-0.3}"

build/wb_probe_audio: build/tools/probe_audio.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

probe_audio: build/wb_probe_audio
	./build/wb_probe_audio

build/wb_probe_find: build/tools/probe_find.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

probe_find: build/wb_probe_find
	./build/wb_probe_find

build/wb_mk_ytpmv_bed: build/tools/mk_ytpmv_bed.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_ytpmv_bed: build/wb_mk_ytpmv_bed
	./build/wb_mk_ytpmv_bed

build/wb_test_video_tools: build/tools/test_video_tools.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_video_tools: build/wb_test_video_tools
	./build/wb_test_video_tools

build/wb_test_transcript: build/tools/test_transcript.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_transcript: build/wb_test_transcript
	./build/wb_test_transcript

build/wb_test_text_edit: tests/test_text_edit.c build/src/wb_transcript.o
	$(CC) $(CFLAGS) $(INC) -c tests/test_text_edit.c -o build/test_text_edit.o
	$(CC) $(CFLAGS) $(INC) -o $@ build/test_text_edit.o build/src/wb_transcript.o -lm

test_text_edit: build/wb_test_text_edit
	./build/wb_test_text_edit

# ---- text-based editing test (R086) ----
build/wb_test_text_based_edit: tests/test_text_based_edit.c $(CORE_OBJS)
	$(CC) $(CFLAGS) $(INC) -c tests/test_text_based_edit.c -o build/test_text_based_edit.o
	$(CXX) $(CXXFLAGS) $(INC) -o $@ build/test_text_based_edit.o $(CORE_OBJS) -lm $(LIBS)

test_text_based_edit: build/wb_test_text_based_edit
	./build/wb_test_text_based_edit

build/wb_test_agent: build/tools/test_agent.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_agent: build/wb_test_agent
	./build/wb_test_agent

build/wb_test_ofx: build/tools/test_ofx.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_ofx: build/wb_test_ofx
	./build/wb_test_ofx

build/wb_test_captions: build/tools/test_captions.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_captions: build/wb_test_captions
	./build/wb_test_captions

# ---- STT caption test (C++ extern "C" for engine linkage) ----
build/wb_test_stt_caption: tests/test_stt_caption.c build/src/wb_stt_caption.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -c tests/test_stt_caption.c -o build/test_stt_caption.o
	$(CXX) $(CXXFLAGS) $(INC) -o $@ build/test_stt_caption.o $(CORE_OBJS) -lm $(LIBS)

test_stt_caption: build/wb_test_stt_caption
	./build/wb_test_stt_caption

build/wb_test_voice_isolate: build/tools/test_voice_isolate.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_voice_isolate: build/wb_test_voice_isolate
	./build/wb_test_voice_isolate

build/wb_test_fcpxml: build/tools/test_fcpxml.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_fcpxml: build/wb_test_fcpxml
	./build/wb_test_fcpxml

build/wb_test_aaf_export: tests/test_aaf_export.c $(CORE_OBJS)
	$(CC) $(CFLAGS) $(INC) -c tests/test_aaf_export.c -o build/test_aaf_export.o
	$(CXX) $(CXXFLAGS) $(INC) -o $@ build/test_aaf_export.o $(CORE_OBJS) -lm $(LIBS)

test_aaf_export: build/wb_test_aaf_export
	./build/wb_test_aaf_export

build/wb_test_loudness_meter: build/tools/test_loudness_meter.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_loudness_meter: build/wb_test_loudness_meter
	./build/wb_test_loudness_meter

build/wb_test_g1: build/tools/test_g1.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_g1: build/wb_test_g1
	./build/wb_test_g1

build/wb_mk_podcast: build/tools/mk_podcast.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_podcast: build/wb_mk_podcast
	./build/wb_mk_podcast

build/wb_mk_srt: build/tools/mk_srt.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_srt: build/wb_mk_srt
	./build/wb_mk_srt

build/wb_mk_burn: build/tools/mk_burn.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_burn: build/wb_mk_burn
	./build/wb_mk_burn

build/wb_mk_ytpmv: build/tools/mk_ytpmv.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_ytpmv: build/wb_mk_ytpmv
	./build/wb_mk_ytpmv

build/wb_mk_smb_ytpmv: build/tools/mk_smb_ytpmv.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_smb_ytpmv: build/wb_mk_smb_ytpmv
	./build/wb_mk_smb_ytpmv

# ---- R136 YTPMV Sampler tool ----
build/wb_mk_ytpmv_sampler: build/tools/mk_ytpmv_sampler.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_ytpmv_sampler: build/wb_mk_ytpmv_sampler
	./build/wb_mk_ytpmv_sampler

# ---- R137 YTPMV Big Mac tool ----
build/wb_mk_ytpmv_bigmac: build/tools/mk_ytpmv_bigmac.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_ytpmv_bigmac: build/wb_mk_ytpmv_bigmac
	./build/wb_mk_ytpmv_bigmac

# ---- R137b YTPMV Big Mac v2 tool ----
build/wb_mk_ytpmv_bigmac2: build/tools/mk_ytpmv_bigmac2.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_ytpmv_bigmac2: build/wb_mk_ytpmv_bigmac2
	./build/wb_mk_ytpmv_bigmac2

# ---- Sample segmentation tools (R153) ----
build/wb_sample_seg: tools/wb_sample_seg.c
	$(CC) $(CFLAGS) -o $@ $< -lm

# R182: now links the core objects, because its hand-rolled WAV parser is gone
# and it calls wb_wav_read_mono instead. Before, it compiled one .c with no
# include path and no libraries - which is exactly why it had to carry its own
# copy of everything the library already provided.
build/wb_sample_slice: build/tools/wb_sample_slice.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

# R183: links the core - its local WAV parser is gone.
build/wb_bpm_detect: build/tools/wb_bpm_detect.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

build/wb_ytpmv_render: build/tools/wb_ytpmv_render.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

# ---- R155 Word splicing arranger ----

# ---- R155 Word splicing arranger ----
build/wb_word_splice: tools/wb_word_splice.c
	$(CC) $(CFLAGS) -o $@ $< -lm

# ---- R157 Sentence mixer ----
# R183: links the core - its local WAV parser is gone.
build/wb_sentence_mix: build/tools/wb_sentence_mix.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

# ---- R154 YTPMV project model + video director ----

# ---- R143 YTPMV v2 tool (multi-sample, formant-preserving) ----

mk_ytpmv_v2: build/wb_mk_ytpmv_v2
	./build/wb_mk_ytpmv_v2 /tmp/kirby_events.csv /tmp/ytpmv_v2_output.mp4 /tmp/kirby_video.mp4

# ---- R144 YTPMV real tool (Edison→Newtone→Slicex workflow) ----
build/wb_mk_ytpmv_real: build/tools/mk_ytpmv_real.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_ytpmv_real: build/wb_mk_ytpmv_real
	./build/wb_mk_ytpmv_real /tmp/sb_all_vocals.wav /tmp/gourmet_race_melody_only.mid /tmp/sb_gourmet_v8.mp4 /tmp/spongebob_ready.mp4

build/wb_mk_ytpmv_ffmpeg: build/tools/mk_ytpmv_ffmpeg.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_ytpmv_ffmpeg: build/wb_mk_ytpmv_ffmpeg
	./build/wb_mk_ytpmv_ffmpeg

# ---- R148 YTPMV Depot Instrument Builder ----
build/wb_mk_ytpmv_depot: build/tools/mk_ytpmv_depot.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_ytpmv_depot: build/wb_mk_ytpmv_depot
	./build/wb_mk_ytpmv_depot spongebob

# ---- R149 End-to-End YTPMV Render ----
build/wb_mk_ytpmv_e2e: build/tools/mk_ytpmv_e2e.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_ytpmv_e2e: build/wb_mk_ytpmv_e2e
	./build/wb_mk_ytpmv_e2e spongebob /tmp/gourmet_race_melody_only.mid /tmp/sb_gourmet_e2e.mp4

# ---- R151 Full YTPMV Render ----
build/wb_mk_ytpmv_full: build/tools/mk_ytpmv_full.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_ytpmv_full: build/wb_mk_ytpmv_full
	./build/wb_mk_ytpmv_full spongebob /tmp/gourmet_race_melody_only.mid /tmp/sb_gourmet_full.mp4

# ---- R152 YTPMV v2 (Signature Sample Approach) ----
build/wb_mk_ytpmv_v2: build/tools/mk_ytpmv_v2.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

# R159: the second (spongebob) invocation previously collided with the
# kirby_events.csv invocation above under the same target name, so GNU make
# silently ran only the first and ignored this one. Split into its own target.
mk_ytpmv_v2_spongebob: build/wb_mk_ytpmv_v2
	./build/wb_mk_ytpmv_v2 spongebob /tmp/gourmet_race_melody_only.mid /tmp/sb_gourmet_v2.mp4

# ---- R152 Chromatic Instrument Renderer ----
build/wb_mk_ytpmv_chromatic: build/tools/mk_ytpmv_chromatic.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_ytpmv_chromatic: build/wb_mk_ytpmv_chromatic
	./build/wb_mk_ytpmv_chromatic "/Users/waefrebeorn/ytpmv_assets/samples_audio/spongebob_voices_0011_midi65.ogg" /tmp/gourmet_race_melody_only.mid /tmp/sb_gourmet_chromatic.mp4

# ---- R152 Pro Tool (uses engine API) ----
build/wb_mk_ytpmv_pro: build/tools/mk_ytpmv_pro.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

mk_ytpmv_pro: build/wb_mk_ytpmv_pro
	./build/wb_mk_ytpmv_pro spongebob /tmp/gourmet_race_melody_only.mid /tmp/sb_gourmet_pro.mp4

## Sample analyzer
build/wb_analyze_samples: tools/analyze_samples.c src/wb_yin.c
	$(CC) $(CFLAGS) -Iinclude -o $@ tools/analyze_samples.c src/wb_yin.c -lm

analyze: build/wb_analyze_samples
	./build/wb_analyze_samples spongebob /tmp/sb_analysis.json

## Instrument builder
build/wb_build_instrument: tools/build_instrument.c
	$(CC) $(CFLAGS) -Iinclude -o $@ tools/build_instrument.c -lm

build_instrument: build/wb_build_instrument
	./build/wb_build_instrument /tmp/sb_analysis.json /tmp/sb_instrument 24

## MIDI Section Analyzer ----
build/wb_mk_ytpmv_sections: build/tools/mk_ytpmv_sections.o build/src/wb_smf.o build/src/wb_core.o build/src/wb_transport.o build/src/wb_ytpmv_composite.o build/src/wb_ytpmv_engine.o build/src/wb_ytpmv_library.o build/src/wb_ytpmv_audio.o build/src/wb_ytpmv_lipsync.o build/src/wb_ytpmv_trigger.o build/src/wb_ytpmv_sync.o build/src/wb_session.o build/src/wb_cmd.o build/src/wb_dsp.o build/src/wb_osc.o build/src/wb_env.o build/src/wb_filter.o build/src/wb_comp.o build/src/wb_reverb.o build/src/wb_delay.o build/src/wb_synth.o build/src/wb_sampler.o build/src/wb_sampler_inst.o build/src/wb_wav.o build/src/wb_midi.o build/src/wb_backend.o
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

analyze_sections: build/wb_mk_ytpmv_sections
	./build/wb_mk_ytpmv_sections /tmp/gourmet_race_melody_only.mid



build/wb_mk_ytp: build/tools/mk_ytp.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

mk_ytp: build/wb_mk_ytp
	./build/wb_mk_ytp

build/wb_mk_tts_podcast: build/tools/mk_tts_podcast.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

build/wb_test_synth_timing: build/tools/test_synth_timing.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_synth_timing: build/wb_test_synth_timing
	./build/wb_test_synth_timing

# Fetch the Piper voice model on demand (NOT vendored in git — it's ~120MB).
# The engine (binary + dylibs) is vendored; only the model is fetched here.
# After this runs once, TTS works fully offline.
tts-voice:
	curl -sL --max-time 300 -o third_party/piper/voices/en_US-ryan-high.onnx \
	  https://huggingface.co/rhasspy/piper-voices/resolve/v1.0.0/en/en_US/ryan/high/en_US-ryan-high.onnx
	curl -sL --max-time 60 -o third_party/piper/voices/en_US-ryan-high.onnx.json \
	  https://huggingface.co/rhasspy/piper-voices/resolve/v1.0.0/en/en_US/ryan/high/en_US-ryan-high.onnx.json
	@echo "TTS voice model fetched -> third_party/piper/voices/en_US-ryan-high.onnx"

build/wb_test_tts: build/tools/test_tts.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_tts: build/wb_test_tts
	./build/wb_test_tts

build/wb_test_hpss: build/tools/test_hpss.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_hpss: build/wb_test_hpss
	./build/wb_test_hpss

build/wb_test_compositor: build/tools/test_compositor.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_compositor: build/wb_test_compositor
	./build/wb_test_compositor

# ---- Metal GPU compositor test ----
build/wb_test_metal: tests/test_metal_compositor.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ tests/test_metal_compositor.c $(CORE_OBJS) -lm $(LIBS)

test_metal: build/wb_test_metal
	./build/wb_test_metal

build/wb_test_surround: tests/test_surround_mix.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_surround: build/wb_test_surround
	./build/wb_test_surround

build/wb_test_voice_polish: build/tools/test_voice_polish.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_voice_polish: build/wb_test_voice_polish
	./build/wb_test_voice_polish

test_export_e2e: build/wb_test_export_e2e
	./build/wb_test_export_e2e

build/wb_test_workspace: build/tools/test_workspace.o build/src/wb_workspace.o
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_workspace: build/wb_test_workspace
	./build/wb_test_workspace

build/wb_test_cgi_agi: build/tools/test_cgi_agi.o build/src/wb_cgi.o build/src/wb_agi.o
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm

build/wb_test_rast: build/tools/test_rast.o build/src/wb_rast.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_rast: build/wb_test_rast
	./build/wb_test_rast

build/wb_test_mesh: build/tools/test_mesh.o build/src/wb_mesh.o build/src/wb_rast.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_mesh: build/wb_test_mesh
	./build/wb_test_mesh

build/wb_test_anim: build/tools/test_anim.o build/src/wb_anim.o build/src/wb_mesh.o build/src/wb_rast.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_anim: build/wb_test_anim
	./build/wb_test_anim

build/wb_test_mod: build/tools/test_mod.o build/src/wb_mod.o build/src/wb_mesh.o build/src/wb_rast.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_mod: build/wb_test_mod
	./build/wb_test_mod

build/wb_test_anim2: build/tools/test_anim2.o build/src/wb_anim.o build/src/wb_mesh.o build/src/wb_rast.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_anim2: build/wb_test_anim2
	./build/wb_test_anim2

build/wb_test_bvh: build/tools/test_bvh.o build/src/wb_bvh.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_bvh: build/wb_test_bvh
	./build/wb_test_bvh

# ---- YTP Director (text description → edit) ----
build/wb_ytp_director: tools/wb_ytp_director.c
	$(CC) $(CFLAGS) $(INC) -o $@ $< -lm

ytp_director_test: build/wb_ytp_director
	./build/wb_ytp_director

build/wb_test_gltf: build/tools/test_gltf.o build/src/wb_gltf.o build/src/wb_mesh.o build/src/wb_rast.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_gltf: build/wb_test_gltf
	./build/wb_test_gltf

build/wb_test_assets: build/tools/test_assets.o build/src/wb_assets.o build/src/wb_gltf.o build/src/wb_mesh.o build/src/wb_rast.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_assets: build/wb_test_assets
	./build/wb_test_assets

build/wb_test_shadowbin: build/tools/test_shadowbin.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_shadowbin: build/wb_test_shadowbin
	./build/wb_test_shadowbin

build/wb_test_duck: build/tools/test_duck.o build/src/wb_duck.o build/src/wb_automation.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_duck: build/wb_test_duck
	./build/wb_test_duck

build/wb_test_perfclip: build/tools/test_perfclip.o build/src/wb_perfclip.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_perfclip: build/wb_test_perfclip
	./build/wb_test_perfclip

build/wb_test_track_folder: build/tests/test_track_folder.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

build/tests/test_track_folder.o: tests/test_track_folder.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -c $< -o $@

test_track_folder: build/wb_test_track_folder
	./build/wb_test_track_folder

build/wb_test_warp: build/tools/test_warp.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ build/tools/test_warp.o $(CORE_OBJS) -lm $(LIBS)

test_warp: build/wb_test_warp
	./build/wb_test_warp

build/wb_test_thumbnail: build/tools/test_thumbnail.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_thumbnail: build/wb_test_thumbnail
	./build/wb_test_thumbnail

build/wb_test_perf_export: build/tools/test_perf_export.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_perf_export: build/wb_test_perf_export
	./build/wb_test_perf_export

# R203: test_mv and test_export_mv were R071 debug programs that opened
# /tmp/mv_script.txt, printed "no script" and returned 1 when it was absent.
# They contained no CHECK() macro, asserted nothing, and had been failing in
# the suite for many cycles while wb_agent_command() - a 1000-line dispatcher
# behind 100+ commands, and the only thing they touched - went untested.
# They are replaced by one gate that self-provisions its own script.
# The old sources are left on disk untouched: deleting someone's work is not
# a repair, and the exporter one is still a useful manual probe.
test_agent_script: build/wb_test_agent_script
	./build/wb_test_agent_script

build/wb_test_agent_script: tests/test_agent_script.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

# ---- export queue test (R078: wired to real node pipeline) ----

build/wb_test_export_queue: tests/test_export_queue.c $(CORE_OBJS)
	$(CC) $(CFLAGS) $(INC) -c tests/test_export_queue.c -o build/test_export_queue.o
	$(CXX) $(CXXFLAGS) $(INC) -o $@ build/test_export_queue.o $(CORE_OBJS) -lm $(LIBS)

test_export_queue: build/wb_test_export_queue
	./build/wb_test_export_queue

build/wb_test_perf_freeze: build/tools/test_perf_freeze.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_perf_freeze: build/wb_test_perf_freeze
	./build/wb_test_perf_freeze

build/wb_test_perf: build/tools/test_perf.o build/src/wb_perf.o build/src/wb_mesh.o build/src/wb_rast.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_perf: build/wb_test_perf
	./build/wb_test_perf

build/wb_test_delivery: build/tools/test_delivery.o build/src/wb_delivery.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_delivery: build/wb_test_delivery
	./build/wb_test_delivery

build/wb_test_wavcache: build/tools/test_wavcache.o build/src/wb_wavcache.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_wavcache: build/wb_test_wavcache
	./build/wb_test_wavcache


build/wb_test_agent_cgi: build/tools/test_agent_cgi.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_agent_cgi: build/wb_test_agent_cgi
	./build/wb_test_agent_cgi

build/wb_test_cgiexport: build/tools/test_cgiexport.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_cgiexport: build/wb_test_cgiexport
	./build/wb_test_cgiexport


test_cgi_agi: build/wb_test_cgi_agi
	./build/wb_test_cgi_agi

build/wb_test_clip_edit: build/tools/test_clip_edit.o build/src/wb_clip_edit.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_clip_edit: build/wb_test_clip_edit
	./build/wb_test_clip_edit

build/wb_test_drum_timing: build/tools/test_drum_timing.o build/src/wb_drums.o build/src/wb_midi_coremidi.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_drum_timing: build/wb_test_drum_timing
	./build/wb_test_drum_timing

build/wb_test_conv: build/tools/test_conv.o build/src/wb_conv.o build/src/wb_fft.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_conv: build/wb_test_conv
	./build/wb_test_conv

build/wb_test_biquad_cascade: build/tools/test_biquad_cascade.o build/src/wb_biquad_cascade_simd.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_biquad_cascade: build/wb_test_biquad_cascade
	./build/wb_test_biquad_cascade

build/wb_test_sat_simd: build/tools/test_sat_simd.o build/src/wb_sat_simd.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_sat_simd: build/wb_test_sat_simd
	./build/wb_test_sat_simd

build/wb_test_granular: build/tools/test_granular.o build/src/wb_granular.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_granular: build/wb_test_granular
	./build/wb_test_granular

build/wb_test_comp_simd: build/tools/test_comp_simd.o build/src/wb_comp_simd.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_comp_simd: build/wb_test_comp_simd
	./build/wb_test_comp_simd

build/wb_test_mix_simd: build/tools/test_mix_simd.o build/src/wb_mix_simd.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_mix_simd: build/wb_test_mix_simd
	./build/wb_test_mix_simd

build/wb_test_stereo: build/tools/test_stereo.o build/src/wb_stereo.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_stereo: build/wb_test_stereo
	./build/wb_test_stereo

build/wb_test_yin: build/tools/test_yin.o build/src/wb_yin.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

# ---- R160: YIN octave + voicing regression tests ------------------------
# Pins the two defects fixed in wb_yin.c (subharmonic octave errors, and
# reporting noise as pitch) so they cannot silently come back.
build/wb_test_yin_confidence: build/tests/test_yin_confidence.o build/src/wb_yin.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_yin_confidence: build/wb_test_yin_confidence
	./build/wb_test_yin_confidence

# ---- R161: beat-grid validity tests -------------------------------------
# The valuable behaviour is REFUSAL: a validator that accepts everything is
# worse than none, since it would silently align a cut to audience applause.
build/wb_test_beatgrid: build/tests/test_beatgrid.o build/src/wb_beatgrid.o build/src/wb_fft.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_beatgrid: build/wb_test_beatgrid
	./build/wb_test_beatgrid

# R163: probe a real file and report the verdict. Synthetic click tracks prove
# the estimator works; this is how you check the audio you actually have.
# R174 probe: beat TIMES (not just bpm) from real audio, next to the verdict
# that says whether the grid may be used at all.
build/wb_probe_bt: build/tools/probe_beat_times.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

build/wb_vm: build/tools/probe_verdict.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

# R183: links the core, because its hand-rolled WAV parser is gone and it now
# calls wb_wav_read_mono. It previously linked exactly three objects, which is
# why it could not reach the library and had to carry its own parser.
build/wb_beat_probe: build/tools/wb_beat_probe.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

beat_probe: build/wb_beat_probe

# R164: verify a render actually CONTAINS its cuts. A cut can be present in
# the file, audio-correct, and still be invisible if the source is a single
# continuous take - so the output has to be measured, not assumed.
build/wb_cut_check: build/tools/wb_cut_check.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

cut_check: build/wb_cut_check

# R166: drive the video-edit primitives (scene/silence/onset/auto-assembly)
# on a real clip. wb_video_edit.c was complete but unreachable - no header, no
# callers - so the Python pipeline was reinventing its job.
build/wb_analyze_clip: build/tools/wb_analyze_clip.o build/src/wb_video_edit.o build/src/wb_beatgrid.o build/src/wb_fft.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

analyze_clip: build/wb_analyze_clip

test_yin: build/wb_test_yin
	./build/wb_test_yin

build/wb_test_phaser: build/tools/test_phaser.o build/src/wb_phaser.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_phaser: build/wb_test_phaser
	./build/wb_test_phaser

build/wb_test_pitch_correct: build/tools/test_pitch_correct.o build/src/wb_pitch_correct.o build/src/wb_yin.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_pitch_correct: build/wb_test_pitch_correct
	./build/wb_test_pitch_correct

build/wb_test_ladder: build/tools/test_ladder.o build/src/wb_ladder.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_ladder: build/wb_test_ladder
	./build/wb_test_ladder

build/wb_test_drum_machine: build/tools/test_drum_machine.o build/src/wb_drum_machine.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_drum_machine: build/wb_test_drum_machine
	./build/wb_test_drum_machine

build/wb_test_drum_rack: tests/test_drum_rack.c build/src/wb_drum_rack.o
	$(CC) $(CFLAGS) $(INC) -o $@ $< build/src/wb_drum_rack.o build/src/wb_wav.o -lm

test_drum_rack: build/wb_test_drum_rack
	./build/wb_test_drum_rack

# R188: was hand-picking objects and missing transitive dependencies
# (undefined symbols at link). It now builds build/tests_test_macro_rack.o then links the core.
build/tests_test_macro_rack.o: tests/test_macro_rack.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -c tests/test_macro_rack.c -o $@

build/wb_test_macro_rack: build/tests_test_macro_rack.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_macro_rack: build/wb_test_macro_rack
	./build/wb_test_macro_rack

build/wb_test_midi_scale: tests/test_midi_scale.c build/src/wb_midi_scale.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_midi_scale.c build/src/wb_midi_scale.o -lm

test_midi_scale: build/wb_test_midi_scale
	./build/wb_test_midi_scale

build/wb_test_midi_generators: tests/test_midi_generators.c build/src/wb_midi_generators.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_midi_generators.c build/src/wb_midi_generators.o -lm

test_midi_generators: build/wb_test_midi_generators
	./build/wb_test_midi_generators

build/wb_test_melody_ai: tests/test_melody_ai.c build/src/wb_melody_ai.o build/src/wb_midi_scale.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_melody_ai.c build/src/wb_melody_ai.o build/src/wb_midi_scale.o -lm

test_melody_ai: build/wb_test_melody_ai
	./build/wb_test_melody_ai

build/wb_test_stem_split: tests/test_stem_split.c build/src/wb_stem_split.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_stem_split.c build/src/wb_stem_split.o -lm

test_stem_split: build/wb_test_stem_split
	./build/wb_test_stem_split

build/wb_test_autoreframe: tests/test_autoreframe.c build/src/wb_autoreframe.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_autoreframe.c build/src/wb_autoreframe.o -lm

test_autoreframe: build/wb_test_autoreframe
	./build/wb_test_autoreframe

build/wb_test_dynamics_adv: tests/test_dynamics_adv.c build/src/wb_dynamics_adv.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_dynamics_adv.c build/src/wb_dynamics_adv.o -lm

test_dynamics_adv: build/wb_test_dynamics_adv
	./build/wb_test_dynamics_adv

build/wb_test_lottie: tests/test_lottie.c build/src/wb_lottie.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_lottie.c build/src/wb_lottie.o -lm

test_lottie: build/wb_test_lottie
	./build/wb_test_lottie

build/wb_test_project_templates: tests/test_project_templates.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ tests/test_project_templates.c $(CORE_OBJS) $(LIBS)

test_project_templates: build/wb_test_project_templates
	./build/wb_test_project_templates

build/wb_test_wavetable: tests/test_wavetable.c build/src/wb_wavetable.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_wavetable.c build/src/wb_wavetable.o -lm

test_wavetable: build/wb_test_wavetable
	./build/wb_test_wavetable

build/wb_test_spatial_audio: tests/test_spatial_audio.c build/src/wb_spatial_audio.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_spatial_audio.c build/src/wb_spatial_audio.o -lm

test_spatial_audio: build/wb_test_spatial_audio
	./build/wb_test_spatial_audio

# R188: was hand-picking objects and missing transitive dependencies
# (undefined symbols at link). It now builds build/tests_test_mastering_pro.o then links the core.
build/tests_test_mastering_pro.o: tests/test_mastering_pro.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -c tests/test_mastering_pro.c -o $@

build/wb_test_mastering_pro: build/tests_test_mastering_pro.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_mastering_pro: build/wb_test_mastering_pro
	./build/wb_test_mastering_pro

# R188: was hand-picking objects and missing transitive dependencies
# (undefined symbols at link). It now builds build/tests_test_master_adv.o then links the core.
build/tests_test_master_adv.o: tests/test_master_adv.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -c tests/test_master_adv.c -o $@

build/wb_test_master_adv: build/tests_test_master_adv.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_master_adv: build/wb_test_master_adv
	./build/wb_test_master_adv

build/wb_test_vocal_synth: tests/test_vocal_synth.c build/src/wb_vocal_synth.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_vocal_synth.c build/src/wb_vocal_synth.o -lm

test_vocal_synth: build/wb_test_vocal_synth
	./build/wb_test_vocal_synth

build/wb_test_mpe: tests/test_mpe.c build/src/wb_mpe.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_mpe.c build/src/wb_mpe.o -lm

test_mpe: build/wb_test_mpe
	./build/wb_test_mpe

build/wb_test_expression: tests/test_expression.c build/src/wb_expression.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ tests/test_expression.c build/src/wb_expression.o $(CORE_OBJS) -lm $(LIBS)

test_expression: build/wb_test_expression
	./build/wb_test_expression

build/wb_test_fuzz: build/tools/test_fuzz.o build/src/wb_fuzz.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_fuzz: build/wb_test_fuzz
	./build/wb_test_fuzz

build/wb_test_audio_to_midi: build/tests/test_audio_to_midi.o build/src/wb_audio_to_midi.o build/src/wb_yin.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_audio_to_midi: build/wb_test_audio_to_midi
	./build/wb_test_audio_to_midi

build/wb_test_karplus: build/tools/test_karplus.o build/src/wb_karplus.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_karplus: build/wb_test_karplus
	./build/wb_test_karplus

build/wb_test_dsp_simd_timing: build/tools/test_dsp_simd_timing.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_dsp_simd_timing: build/wb_test_dsp_simd_timing
	./build/wb_test_dsp_simd_timing

# ---- spectral edit test (standalone: only needs wb_spectral_edit.o + wb_fft.o) ----
build/wb_test_spectral_edit: tests/test_spectral_edit.c build/src/wb_spectral_edit.o build/src/wb_fft.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_spectral_edit.c build/src/wb_spectral_edit.o build/src/wb_fft.o -lm

test_spectral_edit: build/wb_test_spectral_edit
	./build/wb_test_spectral_edit

# ---- spectral fx test (standalone: only needs wb_spectral_fx.o + wb_fft.o) ----
build/wb_test_spectral_fx: tests/test_spectral_fx.c build/src/wb_spectral_fx.o build/src/wb_fft.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_spectral_fx.c build/src/wb_spectral_fx.o build/src/wb_fft.o -lm

test_spectral_fx: build/wb_test_spectral_fx
	./build/wb_test_spectral_fx

# ---- compositor_pro test ----
build/wb_test_compositor_pro: tests/test_compositor_pro.c build/src/wb_compositor_pro.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_compositor_pro.c build/src/wb_compositor_pro.o -lm

# ---- motion blur effect node test (R086) ----
build/wb_test_motion_blur: tests/test_motion_blur.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ tests/test_motion_blur.c $(CORE_OBJS) -lm $(LIBS)

test_motion_blur: build/wb_test_motion_blur
	./build/wb_test_motion_blur

# ---- per-character text animator test ----
build/wb_test_text_animator: tests/test_text_animator.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ tests/test_text_animator.c $(CORE_OBJS) -lm $(LIBS)

test_text_animator: build/wb_test_text_animator
	./build/wb_test_text_animator

build/wb_test_expressions: tests/test_expressions.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_expressions: build/wb_test_expressions
	./build/wb_test_expressions

build/wb_test_screen_record: tests/test_screen_record.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_screen_record: build/wb_test_screen_record
	./build/wb_test_screen_record

build/wb_test_null_object: tests/test_null_object.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_null_object: build/wb_test_null_object
	./build/wb_test_null_object

build/wb_test_3d_camera: tests/test_3d_camera.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_3d_camera: build/wb_test_3d_camera
	./build/wb_test_3d_camera

build/wb_test_realtime_preview: tests/test_realtime_preview.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_realtime_preview: build/wb_test_realtime_preview
	./build/wb_test_realtime_preview

build/wb_test_dvd_author: tests/test_dvd_author.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)
test_dvd_author: build/wb_test_dvd_author
	./build/wb_test_dvd_author

# R195: test_dvd_vm needs no rule of its own - this generic tests/ pattern covers
# it. It is called out here only because the DVD VM encoder gate was the first
# one added after the pattern was introduced, and it verifies that the pattern
# still reaches a test that lives in tests/ and needs only wb_dvd_author.o.
# R197: fog and LOD must measure depth from the camera, not the world origin.
build/wb_test_anim_depth: build/tools/test_anim_depth.o build/src/wb_anim.o build/src/wb_mesh.o build/src/wb_rast.o
	$(CC) $(CFLAGS) $(INC) -o $@ $^ -lm

test_anim_depth: build/wb_test_anim_depth
	./build/wb_test_anim_depth

build/wb_test_dvd_vm: tests/test_dvd_vm.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_dvd_vm: build/wb_test_dvd_vm
	./build/wb_test_dvd_vm

build/wb_test_export: tests/test_export.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_export: build/wb_test_export
	./build/wb_test_export

build/wb_test_hdr_preview: tests/test_hdr_preview.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)
test_hdr_preview: build/wb_test_hdr_preview
	./build/wb_test_hdr_preview

build/wb_test_svg_import: tests/test_svg_import.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)
test_svg_import: build/wb_test_svg_import
	./build/wb_test_svg_import

# R207: this gate gets its OWN copy of wb_youtube_upload.o, built with the API
# base URLs pointed at an unroutable address. The uploader is not a stub - it
# is a 473-line resumable chunked uploader that performs a real OAuth2 POST -
# so the old gate could only assert "returns 0" with a live network and real
# credentials. Pointing the URLs at 127.0.0.1:1 makes any network attempt
# fail fast and locally, so the gate measures the ERROR CONTRACT instead of the
# presence of an internet connection.
#
# The override is confined to this one object; every other binary in the tree
# links the normal build/src/wb_youtube_upload.o with the shipped URLs.
YT_HERMETIC_FLAGS := -DWB_YT_OAUTH_URL='"http://127.0.0.1:1/oauth"' \
                     -DWB_YT_UPLOAD_URL='"http://127.0.0.1:1/upload"'

build/wb_test_youtube_upload.o: src/wb_youtube_upload.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(YT_HERMETIC_FLAGS) $(INC) -c $< -o $@

build/wb_test_youtube_upload: tests/test_youtube_upload.c build/wb_test_youtube_upload.o \
                             $(filter-out build/src/wb_youtube_upload.o,$(CORE_OBJS))
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)
test_youtube_upload: build/wb_test_youtube_upload
	./build/wb_test_youtube_upload

test_compositor_pro: build/wb_test_compositor_pro
	./build/wb_test_compositor_pro

# ---- formant shift test ----
build/wb_test_formant: tests/test_formant.c build/src/wb_formant.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_formant.c build/src/wb_formant.o -lm

test_formant: build/wb_test_formant
	./build/wb_test_formant

# ---- bleep censor test ----
build/wb_test_bleep: tests/test_bleep.c build/src/wb_bleep.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_bleep.c build/src/wb_bleep.o -lm

test_bleep: build/wb_test_bleep
	./build/wb_test_bleep

# ---- kaleidoscope test ----
build/wb_test_kaleidoscope: tests/test_kaleidoscope.c build/src/wb_kaleidoscope.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_kaleidoscope.c build/src/wb_kaleidoscope.o -lm

test_kaleidoscope: build/wb_test_kaleidoscope
	./build/wb_test_kaleidoscope

# ---- chromakey test ----

test_chromakey: build/wb_test_chromakey
	./build/wb_test_chromakey

# ---- datamosh test ----
build/wb_test_datamosh: tests/test_datamosh.c build/src/wb_datamosh.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_datamosh.c build/src/wb_datamosh.o -lm

test_datamosh: build/wb_test_datamosh
	./build/wb_test_datamosh

# ---- audio-reactive color test ----
build/wb_test_audio_color: tests/test_audio_color.c build/src/wb_audio_color.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_audio_color.c build/src/wb_audio_color.o -lm

test_audio_color: build/wb_test_audio_color
	./build/wb_test_audio_color

# ---- auto-wah test ----
build/wb_test_wah: tests/test_wah.c build/src/wb_wah.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_wah.c build/src/wb_wah.o -lm

test_wah: build/wb_test_wah
	./build/wb_test_wah

# ---- restoration test (standalone: only needs wb_restoration.o + wb_fft.o) ----
build/wb_test_restoration: tests/test_restoration.c build/src/wb_restoration.o build/src/wb_fft.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_restoration.c build/src/wb_restoration.o build/src/wb_fft.o -lm

test_restoration: build/wb_test_restoration
	./build/wb_test_restoration

# ---- linked tracks test (full engine) ------------------------------------
build/wb_test_linked_tracks: tests/test_linked_tracks.c $(CORE_OBJS)
	$(CC) $(CFLAGS) $(INC) -c tests/test_linked_tracks.c -o build/test_linked_tracks.o
	$(CXX) $(CXXFLAGS) $(INC) -o $@ build/test_linked_tracks.o $(CORE_OBJS) -lm $(LIBS)

test_linked_tracks: build/wb_test_linked_tracks
	./build/wb_test_linked_tracks

# ---- AI mixing test (standalone: wb_ai_mix + fft + lufs + filter) ----
build/wb_test_ai_mix: tests/test_ai_mix.c build/src/wb_ai_mix.o build/src/wb_fft.o build/src/wb_lufs.o build/src/wb_filter.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_ai_mix.c build/src/wb_ai_mix.o build/src/wb_fft.o build/src/wb_lufs.o build/src/wb_filter.o -lm

test_ai_mix: build/wb_test_ai_mix
	./build/wb_test_ai_mix

# ---- PDC test (standalone: only needs wb_pdc.o) ----
build/wb_test_pdc: tests/test_pdc.c build/src/wb_pdc.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_pdc.c build/src/wb_pdc.o -lm

test_pdc: build/wb_test_pdc
	./build/wb_test_pdc

# ---- podcast production test (standalone: wb_podcast + wb_dsp for biquad) ----
build/wb_test_podcast: tests/test_podcast.c build/src/wb_podcast.o build/src/wb_filter.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_podcast.c build/src/wb_podcast.o build/src/wb_filter.o -lm

test_podcast: build/wb_test_podcast
	./build/wb_test_podcast

build/wb_test_transitions_pro: tests/test_transitions_pro.c build/src/wb_transitions_pro.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_transitions_pro.c build/src/wb_transitions_pro.o -lm

test_transitions_pro: build/wb_test_transitions_pro
	./build/wb_test_transitions_pro

build/wb_test_cloud_collab: tests/test_cloud_collab.c build/src/wb_cloud_collab.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_cloud_collab.c build/src/wb_cloud_collab.o -lm

test_cloud_collab: build/wb_test_cloud_collab
	./build/wb_test_cloud_collab

# ---- score/notation test (standalone: only needs wb_score.o) ----
build/wb_test_score: tests/test_score.c build/src/wb_score.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_score.c build/src/wb_score.o -lm

test_score: build/wb_test_score
	./build/wb_test_score

# ---- sonogram test (standalone: only needs wb_sonogram.o + wb_fft.o) ----
build/wb_test_sonogram: tests/test_sonogram.c build/src/wb_sonogram.o build/src/wb_fft.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_sonogram.c build/src/wb_sonogram.o build/src/wb_fft.o -lm

test_sonogram: build/wb_test_sonogram
	./build/wb_test_sonogram

# Session view test — standalone module, only needs wb_session_view.o
build/wb_test_session_view: tests/test_session_view.c build/src/wb_session_view.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_session_view.c build/src/wb_session_view.o -lm

test_session_view: build/wb_test_session_view
	./build/wb_test_session_view

# ---- cloud sync test (full engine) ------------------------------------
build/wb_test_cloud: tests/test_cloud.c $(CORE_OBJS)
	$(CC) $(CFLAGS) $(INC) -c tests/test_cloud.c -o build/test_cloud.o
	$(CXX) $(CXXFLAGS) $(INC) -o $@ build/test_cloud.o $(CORE_OBJS) -lm $(LIBS)

test_cloud: build/wb_test_cloud
	./build/wb_test_cloud

# ---- subtitle translation test (standalone: wb_subtitle_translate + wb_transcript) ----
# R188: was hand-picking objects and missing transitive dependencies
# (undefined symbols at link). It now builds build/tests_test_subtitle_translate.o then links the core.
build/tests_test_subtitle_translate.o: tests/test_subtitle_translate.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) -c tests/test_subtitle_translate.c -o $@

build/wb_test_subtitle_translate: build/tests_test_subtitle_translate.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)

test_subtitle_translate: build/wb_test_subtitle_translate
	./build/wb_test_subtitle_translate

build/wb_test_chord_ai: tests/test_chord_ai.c build/src/wb_chord_ai.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_chord_ai.c build/src/wb_chord_ai.o -lm

test_chord_ai: build/wb_test_chord_ai
	./build/wb_test_chord_ai

build/wb_test_color_grading: tests/test_color_grading.c build/src/wb_color_grading.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_color_grading.c build/src/wb_color_grading.o -lm

test_color_grading: build/wb_test_color_grading
	./build/wb_test_color_grading

# ---- Video edit graph test (R084) ----
# Link against all engine objects (same approach as selftest)
build/wb_test_edit: tests/test_edit.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_edit: build/wb_test_edit
	./build/wb_test_edit

build/wb_test_ffmpeg_filters: tests/test_ffmpeg_filters.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ffmpeg_filters: build/wb_test_ffmpeg_filters
	./build/wb_test_ffmpeg_filters

build/wb_test_chromakey: tests/test_chromakey.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)


# ---- YTP Effects Engine test (R094) ----
build/wb_test_ytp_fx: tests/test_ytp_fx.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytp_fx: build/wb_test_ytp_fx
	./build/wb_test_ytp_fx

# ---- YTPMV + Dark Arts test (R094b/c) ----
build/wb_test_ytpmv_darkarts: tests/test_ytpmv_darkarts.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytpmv_darkarts: build/wb_test_ytpmv_darkarts
	./build/wb_test_ytpmv_darkarts

# ---- YTP Combo Effects test (R094f) ----
build/wb_test_ytp_combo: tests/test_ytp_combo.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytp_combo: build/wb_test_ytp_combo
	./build/wb_test_ytp_combo

# ---- YTP Remaining test (R094g) ----
build/wb_test_ytp_remaining: tests/test_ytp_remaining.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytp_remaining: build/wb_test_ytp_remaining
	./build/wb_test_ytp_remaining

# ---- YTPMV Sync Engine test (R095) ----
build/wb_test_ytpmv_sync: tests/test_ytpmv_sync.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytpmv_sync: build/wb_test_ytpmv_sync
	./build/wb_test_ytpmv_sync

# ---- VGMusic MIDI Parser test (R096) ----
build/wb_test_vgm: tests/test_vgm.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_vgm: build/wb_test_vgm
	./build/wb_test_vgm

# ---- YTPMV Machine test (R097) ----
build/wb_test_ytpmv_machine: tests/test_ytpmv_machine.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytpmv_machine: build/wb_test_ytpmv_machine
	./build/wb_test_ytpmv_machine

# ---- 3D Overlay test (R098) ----
build/wb_test_3d_overlay: tests/test_3d_overlay.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_3d_overlay: build/wb_test_3d_overlay
	./build/wb_test_3d_overlay

# ---- R099 Video Poopisms test ----
build/wb_test_ytp_video_fx: tests/test_ytp_video_fx.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytp_video_fx: build/wb_test_ytp_video_fx
	./build/wb_test_ytp_video_fx

# ---- R100 YTPMV Renderer test ----
build/wb_test_ytpmv_renderer: tests/test_ytpmv_renderer.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytpmv_renderer: build/wb_test_ytpmv_renderer
	./build/wb_test_ytpmv_renderer

# ---- R101 Glitch Effects test ----
build/wb_test_ytp_glitch: tests/test_ytp_glitch.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytp_glitch: build/wb_test_ytp_glitch
	./build/wb_test_ytp_glitch

# ---- R108 Matte Painting + Cutout test ----
build/wb_test_matte_fx: tests/test_matte_fx.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_matte_fx: build/wb_test_matte_fx
	./build/wb_test_matte_fx

# ---- R128 VFX Engine test ----
build/wb_test_ytpmv_vfx: tests/test_ytpmv_vfx.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytpmv_vfx: build/wb_test_ytpmv_vfx
	./build/wb_test_ytpmv_vfx

# ---- R131 Multi-Character Engine test ----
build/wb_test_ytpmv_multi: tests/test_ytpmv_multi.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytpmv_multi: build/wb_test_ytpmv_multi
	./build/wb_test_ytpmv_multi

# ---- R135 Source Library test ----
build/wb_test_ytpmv_library: tests/test_ytpmv_library.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytpmv_library: build/wb_test_ytpmv_library
	./build/wb_test_ytpmv_library

# ---- R131b Lip-Sync / Viseme Engine test ----
build/wb_test_ytpmv_lipsync: tests/test_ytpmv_lipsync.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytpmv_lipsync: build/wb_test_ytpmv_lipsync
	./build/wb_test_ytpmv_lipsync

# ---- YTPMV Compositing Engine test ----
build/wb_test_ytpmv_composite: tests/test_ytpmv_composite.c build/src/wb_ytpmv_composite.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_ytpmv_composite.c build/src/wb_ytpmv_composite.o -lm

test_ytpmv_composite: build/wb_test_ytpmv_composite
	./build/wb_test_ytpmv_composite

# ---- R109 Beat Grid test ----
build/wb_test_beat_grid: tests/test_beat_grid.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_beat_grid: build/wb_test_beat_grid
	./build/wb_test_beat_grid

# ---- R112 Melody Follow test ----
build/wb_test_melody_follow: tests/test_melody_follow.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_melody_follow: build/wb_test_melody_follow
	./build/wb_test_melody_follow

# ---- R102 Sampler + Piano Roll test ----
build/wb_test_sampler_inst: tests/test_sampler_inst.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_sampler_inst: build/wb_test_sampler_inst
	./build/wb_test_sampler_inst

# ---- R103 Composition test ----
build/wb_test_composition: tests/test_composition.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_composition: build/wb_test_composition
	./build/wb_test_composition

# ---- R104 YTPMV Production test ----
build/wb_test_ytpmv_prod: tests/test_ytpmv_prod.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_ytpmv_prod: build/wb_test_ytpmv_prod
	./build/wb_test_ytpmv_prod

# ---- Procedural video generation test (R084) ----
build/wb_test_procedural: tests/test_procedural.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_procedural: build/wb_test_procedural
	./build/wb_test_procedural

# ---- Professional video FX test (R085) ----
build/wb_test_video_fx_pro: tests/test_video_fx_pro.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_video_fx_pro: build/wb_test_video_fx_pro
	./build/wb_test_video_fx_pro

# ---- Mesh warp / puppet tool test (R086) ----
build/wb_test_mesh_warp: tests/test_mesh_warp.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_mesh_warp: build/wb_test_mesh_warp
	./build/wb_test_mesh_warp

# ---- GPU particle system test (standalone: only needs wb_particle_gpu.o) ----
build/wb_test_particle_gpu: tests/test_particle_gpu.c build/src/wb_particle_gpu.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_particle_gpu.c build/src/wb_particle_gpu.o -lm

test_particle_gpu: build/wb_test_particle_gpu
	./build/wb_test_particle_gpu

# ---- MIDI remote test (standalone: only needs wb_midi_remote.o) ----
build/wb_test_midi_remote: tests/test_midi_remote.c build/src/wb_midi_remote.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_midi_remote.c build/src/wb_midi_remote.o -lm

test_midi_remote: build/wb_test_midi_remote
	./build/wb_test_midi_remote

# G25 fix: header dependency tracking (stale-object nondeterminism)
# $(wildcard build/*/*.d) is depth-limited and silently missed 10 VST3
# dep files under build/third_party/vst3sdk/ at depth 3+, so editing a VST3
# header did not rebuild its objects. find covers any depth.
#
# Restrict to .d files that describe an OBJECT. A target whose recipe compiles
# a .c straight into $@ (rather than via its .o) makes -MMD write build/<name>.d
# instead, and that file declares `build/<name>: source.c headers...` — so once
# -include reads it, make appends the .c and every header to $^ and the link
# dies with "cannot specify -o when generating multiple output files". It is a
# silent, permanent breakage of that target: the .d is never regenerated, so
# the build stays broken across clean rebuilds of the objects.
# Only */*.d (object-level deps) are included; build/*.d is not.
-include $(shell find build -mindepth 2 -name '*.d' 2>/dev/null)

# ---- stereoscopic 3D edit test (standalone: only needs wb_3d_edit.o) ----
build/wb_test_3d_edit: tests/test_3d_edit.c build/src/wb_3d_edit.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_3d_edit.c build/src/wb_3d_edit.o -lm

test_3d_edit: build/wb_test_3d_edit
	./build/wb_test_3d_edit

# ---- stabilize2 test (standalone: only needs wb_stabilize2.o) ----
build/wb_test_stabilize2: tests/test_stabilize2.c build/src/wb_stabilize2.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_stabilize2.c build/src/wb_stabilize2.o -lm

test_stabilize2: build/wb_test_stabilize2
	./build/wb_test_stabilize2

# ---- modulation matrix test (standalone: only needs wb_mod_matrix.o) ----
build/wb_test_mod_matrix: tests/test_mod_matrix.c build/src/wb_mod_matrix.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_mod_matrix.c build/src/wb_mod_matrix.o -lm

test_mod_matrix: build/wb_test_mod_matrix
	./build/wb_test_mod_matrix

# ---- audio analysis test (standalone: wb_analysis + wb_fft) ----
build/wb_test_analysis: tests/test_analysis.c build/src/wb_analysis.o build/src/wb_fft.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_analysis.c build/src/wb_analysis.o build/src/wb_fft.o -lm

test_analysis: build/wb_test_analysis
	./build/wb_test_analysis

# ---- spatial audio panner test (standalone: only needs wb_atmos.o) ----
build/wb_test_atmos: tests/test_atmos.c build/src/wb_atmos.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_atmos.c build/src/wb_atmos.o -lm

test_atmos: build/wb_test_atmos
	./build/wb_test_atmos

# ---- AI arrangement test (standalone: only needs wb_arrange_ai.o) ----
build/wb_test_arrange_ai: tests/test_arrange_ai.c build/src/wb_arrange_ai.o
	$(CC) $(CFLAGS) $(INC) -o $@ tests/test_arrange_ai.c build/src/wb_arrange_ai.o -lm

test_arrange_ai: build/wb_test_arrange_ai
	./build/wb_test_arrange_ai

# ---- Per-layer mask node test (R090) ----
build/wb_test_mask_node: tests/test_mask_node.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $< $(filter %.o,$^) $(LIBS)

test_mask_node: build/wb_test_mask_node
	./build/wb_test_mask_node

# ---- SDL preview window (standalone) ----
build/wb_sdl_preview: src/wb_sdl_preview.c $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -DBUILD_STANDALONE -o $@ src/wb_sdl_preview.c $(CORE_OBJS) $(LIBS)

sdl_preview: build/wb_sdl_preview
	./build/wb_sdl_preview

