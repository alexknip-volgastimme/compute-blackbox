.PHONY: all firmware test check bench m3-dev m4-dev
all: firmware test
firmware:
	sh tools/build.sh
test:
	mkdir -p build/host
	python3 tools/gains.py > build/host/gains.inc
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/audio -Ibuild/host firmware/audio/mode.c firmware/audio/raw.c tests/audio.c -lm -o build/host/audio
	build/host/audio
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/audio firmware/audio/gate.c tests/gate.c -lm -o build/host/gate
	build/host/gate
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/audio firmware/audio/tuner.c tests/tuner.c -lm -o build/host/tuner
	build/host/tuner
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/audio -Ibuild/host firmware/audio/mode.c firmware/audio/raw.c tests/activation.c -o build/host/activation
	build/host/activation
	python3 tools/usb_filter.py > build/host/usb_coeff.inc
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/usb -DCOMPUTE_M3=1 -Ifirmware/audio -Ibuild/host firmware/audio/mode.c firmware/audio/raw.c firmware/audio/gate.c firmware/audio/tuner.c firmware/usb/asrc.c tests/activation.c -o build/host/m3-activation
	build/host/m3-activation
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -DCOMPUTE_M3=1 -DCOMPUTE_M4=1 -Ifirmware/audio -Ifirmware/usb -Ibuild/host firmware/audio/mode.c firmware/audio/raw.c firmware/audio/gate.c firmware/audio/tuner.c firmware/usb/asrc.c firmware/audio/effect_route.c tests/panel.c -lm -o build/host/panel
	build/host/panel
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -DCOMPUTE_M3=1 -Itests/usb-model -Ifirmware/audio -Ifirmware/usb -Ibuild/host firmware/audio/mode.c firmware/audio/raw.c firmware/audio/gate.c firmware/audio/tuner.c firmware/usb/asrc.c tests/usb.c -lm -o build/host/m3-usb
	build/host/m3-usb
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror tests/lcd.c -o build/host/lcd
	build/host/lcd
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror tests/lcd_stream.c -o build/host/lcd-stream
	build/host/lcd-stream
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror tests/dma_history.c -o build/host/dma-history
	build/host/dma-history
	python3 tests/test_m2_clocks.py
	python3 tests/test_m2_digital.py
check: firmware test
	python3 tests/package.py

m4-dev:
	sh tools/build.sh m4
	python3 tests/package.py build/m4-route-02

m3-dev:
	sh tools/build.sh m3
	python3 tests/package.py build/m3-core-04

.PHONY: m3-trace
m3-trace:
	sh tools/build.sh m3-trace
	python3 tests/package.py build/m3-core-trace-04

bench:
	set -e; for profile in perf trace; do for rate in 44100 48000; do for n in 64 32 16; do \
		sh tools/build.sh $$profile $$rate-$$n; \
		python3 tests/package.py build/bench-$$profile-$$rate-$$n; \
	done; done; done

.PHONY: installer-check
installer-check: check
	node tests/installer.mjs
	node tests/recovery.mjs

.PHONY: m5-dev m5-dma-bench kentaur
m5-dev:
	sh tools/build.sh m5
	python3 tests/package.py build/m5-dma16-01

m5-dma-bench: m5-dev
	set -e; for frames in 32 64; do sh tools/build.sh m5 $$frames; python3 tests/package.py build/m5-dma$$frames-01; done

kentaur: build/modules/KENTAUR.llfx
build/modules/KENTAUR.llfx: modules/kentaur/module.json modules/kentaur/kentaur.c sdk/llfx/llfx.h sdk/llfx/build.py $(wildcard modules/kentaur/*.h)
	python3 sdk/llfx/build.py modules/kentaur/module.json modules/kentaur/kentaur.c "build/modules/KENTAUR.llfx"

.PHONY: m5-accept
m5-accept: m5-dma-bench kentaur
	python3 -c 'import json; s=json.load(open("modules/kentaur/module.json")); s.update(name="Probe", parameters=s["parameters"][:3], state_bytes=0, version=1); print(json.dumps(s))' > build/modules/probe.json
	python3 sdk/llfx/build.py build/modules/probe.json tests/llfx_probe.c build/modules/probe.llfx
	mkdir -p build/host
	python3 tools/gains.py > build/host/gains.inc
	python3 tools/usb_filter.py > build/host/usb_coeff.inc
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -DCOMPUTE_M3=1 -DCOMPUTE_M4=1 -DCOMPUTE_M5=1 -Ifirmware/audio -Ifirmware/usb -Ibuild/host firmware/audio/mode.c firmware/audio/raw.c firmware/audio/gate.c firmware/audio/tuner.c firmware/audio/effect_route.c firmware/usb/asrc.c tests/activation.c -o build/host/m5-activation
	build/host/m5-activation
	set -e; for profile in 5:16 4:32 3:64; do \
	$(CC) -DBOOT_MODE=$${profile%:*} -std=c11 -O2 -shared -fPIC -Wall -Wextra -Werror -Wno-unused-function -DCOMPUTE_M3=1 -DCOMPUTE_M4=1 -DCOMPUTE_M5=1 -Isdk/llfx -Itests/usb-model -Ifirmware/audio -Ifirmware/usb -Ibuild/host firmware/audio/mode.c firmware/audio/raw.c firmware/audio/gate.c firmware/audio/tuner.c firmware/audio/effect_route.c firmware/usb/asrc.c tests/m5_pedal.c -lm -o build/host/m5-pedal-$${profile#*:}.so; \
	DMA_FRAMES=$${profile#*:} node tests/m5_accept.mjs; \
	done

.PHONY: m6-dev m6-accept
m6-dev:
	sh tools/build.sh m6
	python3 tests/package.py build/m6-store-02

M6_MODEL = -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -DCOMPUTE_M3=1 -DCOMPUTE_M4=1 -DCOMPUTE_M5=1 -DCOMPUTE_M6=1 -Isdk/llfx -Itests/usb-model -Ifirmware/audio -Ifirmware/usb -Ibuild/host
M6_AUDIO = firmware/audio/mode.c firmware/audio/raw.c firmware/audio/gate.c firmware/audio/tuner.c firmware/audio/effect_route.c firmware/usb/asrc.c
.PHONY: unified-store-test
unified-store-test:
	mkdir -p build/host
	python3 tools/gains.py > build/host/gains.inc
	python3 tools/usb_filter.py > build/host/usb_coeff.inc
	$(CC) $(M6_MODEL) -Dllfx_process=mistress_process -DLLFX_SAMPLE_RATE=48000 -c modules/mistress/mistress.c -o build/host/store-mistress.o
	$(CC) $(M6_MODEL) -Dllfx_process=digital_delay_process -DLLFX_WET_FRAMES=64 -c modules/digital-delay/delay.c -o build/host/store-wet-delay.o
	$(CC) $(M6_MODEL) -DCOMPUTE_M7=1 -DCOMPUTE_UNIFIED=1 -DCOMPUTE_ADAPTIVE=1 -DCOMPUTE_WET=1 -DLLFX_SAMPLE_RATE=48000 \
	    -ffunction-sections -fdata-sections -Wl,--gc-sections $(M6_AUDIO) modules/kentaur/kentaur.c build/host/store-mistress.o build/host/store-wet-delay.o tests/unified_store.c -lm -o build/host/unified-store
	build/host/unified-store web/modules/pedal-effects-v1/KENTAUR.llfx web/modules/pedal-effects-v1/NAM-DUAL.llfx web/modules/pedal-effects-v1/ir/Atlanta.llir archive/llfx/legacy/pedal-effects-v1/squash.llfx
	python3 -c 'import json, subprocess; catalog=json.load(open("web/modules/catalog.json")); subprocess.run(["build/host/unified-store", "--catalog", *("web/modules/"+m["file"] for m in catalog["modules"] if m["origin"]=="COMPUTE")], check=True)'

m6-accept: m6-dev m5-accept
	$(CC) $(M6_MODEL) $(M6_AUDIO) tests/activation.c -o build/host/m6-activation
	build/host/m6-activation
	$(CC) $(M6_MODEL) $(M6_AUDIO) tests/m6_store.c -lz -lm -o build/host/m6-store
	build/host/m6-store build/modules/KENTAUR.llfx build/host/m6-installed.bin archive/llfx/muff-pro/MUFF-PRO-v4.llfx
	$(CC) $(M6_MODEL) -shared -fPIC $(M6_AUDIO) tests/m5_pedal.c -lm -o build/host/m6-pedal.so
	PEDAL_MODEL=build/host/m6-pedal.so node tests/m6_accept.mjs
	node tests/recovery.mjs --working-baseline build/m6-store-02
	node tests/installer.mjs

.PHONY: adaptive adaptive-test mistress digital-delay
mistress: build/modules/MISTRESS.llfx
build/modules/MISTRESS.llfx: modules/mistress/module.json modules/mistress/mistress.c sdk/llfx/llfx.h sdk/llfx/build.py $(wildcard modules/mistress/*.h)
	python3 sdk/llfx/build.py modules/mistress/module.json modules/mistress/mistress.c build/modules/MISTRESS.llfx

digital-delay wet-delay: tempo-delay

# Older firmware register-model tests exercise the original ABI and CPU profiles.
SYNC_FIXTURE := build/host/fixtures/delay-sync.llfx
WET_FIXTURE := build/host/fixtures/delay-wet.llfx
$(SYNC_FIXTURE): tests/fixtures/digital-delay/synchronous.json modules/digital-delay/delay.c modules/digital-delay/side.h sdk/llfx/build.py sdk/llfx/llfx.h
	python3 sdk/llfx/build.py $< $(word 2,$^) $@
$(WET_FIXTURE): tests/fixtures/digital-delay/wet.json modules/digital-delay/delay.c modules/digital-delay/side.h sdk/llfx/build.py sdk/llfx/llfx.h
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

adaptive: kentaur mistress digital-delay
	sh tools/build.sh adaptive
	python3 tests/package.py build/m6-chain-01

M6_MISTRESS = web/firmware/m8-cab-02/quick-loader/MISTRESS.llfx
TEST_MISTRESS = $(M6_MISTRESS)
m7-test: TEST_MISTRESS = build/modules/MISTRESS.llfx

adaptive-test: kentaur mistress $(SYNC_FIXTURE)
	mkdir -p build/host
	python3 tools/gains.py > build/host/gains.inc
	python3 tools/usb_filter.py > build/host/usb_coeff.inc
	$(CC) $(M6_MODEL) -DLLFX_SAMPLE_RATE=48000 -Dllfx_process=mistress_process -c modules/mistress/mistress.c -o build/host/mistress.o
	$(CC) $(M6_MODEL) -DLLFX_SAMPLE_RATE=48000 -Dllfx_process=digital_delay_process -c modules/digital-delay/delay.c -o build/host/delay.o
	$(CC) $(M6_MODEL) -DCOMPUTE_ADAPTIVE=1 build/host/delay.o build/host/mistress.o $(M6_AUDIO) -DLLFX_SAMPLE_RATE=48000 modules/kentaur/kentaur.c tests/adaptive.c -lm -o build/host/adaptive
	build/host/adaptive build/modules/KENTAUR.llfx $(M6_MISTRESS) $(SYNC_FIXTURE)
	python3 tests/latency_modules.py

.PHONY: wet wet-delay wet-host wet-test
wet: wet-delay
	sh tools/build.sh wet
	python3 tests/package.py build/m6-usb-01

wet-host: $(WET_FIXTURE) $(SYNC_FIXTURE) kentaur mistress ritmik-amp
	mkdir -p build/host
	python3 tools/gains.py > build/host/gains.inc
	python3 tools/usb_filter.py > build/host/usb_coeff.inc
	$(CC) $(M6_MODEL) -Dllfx_process=mistress_process -DLLFX_SAMPLE_RATE=48000 -c modules/mistress/mistress.c -o build/host/mistress.o
	$(CC) $(M6_MODEL) -Dllfx_process=sync_delay -c modules/digital-delay/delay.c -o build/host/sync-delay.o
	$(CC) $(M6_MODEL) -Dllfx_process=digital_delay_process -DLLFX_WET_FRAMES=64 -c modules/digital-delay/delay.c -o build/host/wet-delay.o
	$(CC) $(M6_MODEL) -Dllfx_process=ritmik_process -DLLFX_SAMPLE_RATE=48000 -c modules/pedal-effects/ritmik-amp/amp.c -o build/host/ritmik.o
	$(CC) $(M6_MODEL) -DLLFX_SAMPLE_RATE=48000 -Dllfx_process=reverse_process -c modules/pedal-effects/reverse-delay.c -o build/host/reverse.o
	$(CC) $(M6_MODEL) -DLLFX_SAMPLE_RATE=48000 -DTEST_LIVE_FOOT -Dllfx_process=fluerescent_process -c tests/fluerescent_micro.c -o build/host/live-foot-micro.o
	$(CC) $(M6_MODEL) -DTEST_AMP_CHAIN -DTEST_REVERSE_TAILS -DTEST_LIVE_FOOT build/host/reverse.o build/host/live-foot-micro.o -DCOMPUTE_ADAPTIVE=1 -DCOMPUTE_WET=1 -DLLFX_SAMPLE_RATE=48000 build/host/ritmik.o $(M6_AUDIO) modules/kentaur/kentaur.c build/host/mistress.o build/host/sync-delay.o build/host/wet-delay.o tests/wet.c -lm -o build/host/wet

wet-test: wet-host
	build/host/wet build/modules/KENTAUR.llfx $(TEST_MISTRESS) $(WET_FIXTURE)
	build/host/wet build/modules/KENTAUR.llfx $(TEST_MISTRESS) $(WET_FIXTURE) build/modules/pedal-effects/ritmik-amp.llfx
	python3 tests/wet_module.py

.PHONY: wireless-library-test
wireless-library-test: M6_MODEL += -DCOMPUTE_M7=1
wireless-library-test: wet-host
	build/host/wet --library-transfer build/modules/KENTAUR.llfx web/modules/pedal-effects-v1/NAM-DUAL.llfx web/modules/pedal-effects-v1/ir/1960A.llir

M8_DIR = $(shell sh tools/build.sh m8-dir)

.PHONY: m9-ble m9-ble-test
m9-ble:
	sh tools/build.sh m9-ble
m9-ble-test:
	mkdir -p build/host
	python3 tools/gains.py > build/host/gains.inc
	python3 firmware/ble/pack_rf.py > build/host/packed_rf.h
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -DCOMPUTE_M3=1 -DCOMPUTE_BLE=1 -Ifirmware/audio -Ibuild/host firmware/audio/mode.c firmware/audio/raw.c tests/audio.c -lm -o build/host/ble-audio
	build/host/ble-audio
	set -e; for modern in 0 1; do \
	    $(CC) -std=gnu11 -O2 -ffunction-sections -fdata-sections -DCOMPUTE_MODERN=$$modern \
	        -DBT_EXPERIMENT_ZERO_END=1 -DBT_EXPERIMENT_WIFI_DMA_OFF=1 -Ibuild/host -Ifirmware/ble \
	        -Ithird_party/optimist-ble/tests -Ithird_party/optimist-ble/hal -Ithird_party/optimist-ble/src \
	        -c tests/ble_transport.c -o build/host/ble-test.o; \
	    $(CC) -no-pie -Wl,--gc-sections,-T,tests/ble-test.ld build/host/ble-test.o -o build/host/ble-transport; \
	    build/host/ble-transport; \
	done
	node tests/bluetooth_report.mjs

.PHONY: m8 m8-test m7-test
m8: tempo-delay
	sh tools/build.sh m8
	python3 tests/package.py $(M8_DIR)

.PHONY: tempo-delay
tempo-delay: build/modules/DIGITAL-DELAY-TEMPO.llfx
build/modules/DIGITAL-DELAY-TEMPO.llfx: modules/digital-delay/tempo.json modules/digital-delay/delay.c sdk/llfx/llfx.h sdk/llfx/build.py $(wildcard modules/digital-delay/*.h)
	python3 sdk/llfx/build.py modules/digital-delay/tempo.json modules/digital-delay/delay.c build/modules/DIGITAL-DELAY-TEMPO.llfx

m8-test: unified-store-test
m8-test: build/modules/pedal-effects/usbmaschine.llfx nam m7-test build/modules/pedal-effects/quadramaschine.llfx tempo-delay build/modules/pedal-effects/room.llfx build/modules/pedal-effects/reverse-delay.llfx build/modules/pedal-effects/stimmaschine.llfx build/host/fixtures/raw-input.llfx
	python3 sdk/llfx/categories.py --check
	$(CC) -std=c11 -Wall -Wextra -Werror tests/preset_clock.c -o build/host/preset-clock
	build/host/preset-clock
	build/host/wet --nam-lane web/modules/pedal-effects-v1/NAM-DUAL.llfx
	build/host/wet --clock-upgrade web/firmware/m8-cab-02/quick-loader/DIGITAL-DELAY-TEMPO.llfx build/modules/DIGITAL-DELAY-TEMPO.llfx
	build/host/wet --reverse-tails build/modules/pedal-effects/reverse-delay.llfx
	build/host/wet --levels build/modules/DIGITAL-DELAY-TEMPO.llfx build/modules/pedal-effects/room.llfx
	python3 tests/wet_module.py build/modules/DIGITAL-DELAY-TEMPO.llfx
	node tests/editor.mjs
	node tests/storage.mjs
	build/host/wet --metadata build/modules/pedal-effects/stimmaschine.llfx
	python3 tests/widget_hints.py build/host/widget-probes --host build/host/wet
	build/host/wet --aux-audio build/modules/pedal-effects/usbmaschine.llfx
	$(CC) -std=c11 -O2 -Wall -Werror -Isdk/llfx tests/usbmaschine.c -o build/host/usbmaschine
	build/host/usbmaschine
	build/host/wet --raw-input build/host/fixtures/raw-input.llfx
	node tests/raw_input.mjs
	build/host/wet --snapshot32 $(SNAPSHOT32_FIXTURE)
	build/host/wet --quadramaschine archive/llfx/quadramaschine/v14/quadramaschine.llfx
	build/host/wet --midi-router $(filter-out %split.llfx,$(MIDI_FIXTURES))
	build/host/wet --midi-poly build/host/fixtures/midi-poly.llfx

build/host/fixtures/raw-input.llfx: tests/fixtures/raw-input/module.json tests/fixtures/raw-input/probe.c sdk/llfx/build.py sdk/llfx/llfx.h
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

SNAPSHOT32_FIXTURE = build/host/fixtures/snapshot32.llfx
m8-test: $(SNAPSHOT32_FIXTURE)

$(SNAPSHOT32_FIXTURE): tests/fixtures/snapshot32/manifest.py tests/fixtures/snapshot32/probe.c sdk/llfx/build.py sdk/llfx/llfx.h
	mkdir -p $(@D)
	python3 $< > $(@:.llfx=.json)
	python3 sdk/llfx/build.py $(@:.llfx=.json) $(word 2,$^) $@

MIDI_FIXTURES = $(addprefix build/host/fixtures/midi-,$(addsuffix .llfx,source sink wet split))
m8-test: $(MIDI_FIXTURES) build/host/fixtures/midi-poly.llfx
build/host/fixtures/midi-poly.llfx: tests/fixtures/midi/poly.json tests/fixtures/midi/poly.c sdk/llfx/build.py sdk/llfx/midi.h sdk/llfx/llfx.h
	mkdir -p $(@D)
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

.PHONY: midi-emu-test
midi-emu-test: m8 $(MIDI_FIXTURES)
	python3 tests/midi_compumulator.py "$$(python3 tools/build_artifacts.py $(M8_DIR))"

build/host/fixtures/midi-%.llfx: tests/fixtures/midi/manifest.py tests/fixtures/midi/probe.c sdk/llfx/build.py sdk/llfx/midi.h sdk/llfx/llfx.h
	mkdir -p $(@D)
	python3 $< $* $(@:.llfx=.json)
	python3 sdk/llfx/build.py $(@:.llfx=.json) $(word 2,$^) $@

m7-test: M6_MODEL += -DCOMPUTE_M7=1
m7-test: wet-test build/modules/pedal-effects/fluerescent-micro.llfx
	build/host/wet --live-foot build/modules/pedal-effects/fluerescent-micro.llfx
	$(CC) $(M6_MODEL) -DLLFX_SAMPLE_RATE=48000 tests/fluerescent_micro.c -o build/host/fluerescent-micro
	build/host/fluerescent-micro
	build/host/wet --commands web/modules/pedal-effects-v1/optical-vibe.llfx
	build/host/wet --preset-boot build/modules/KENTAUR.llfx
	build/host/wet --live-toggle build/modules/KENTAUR.llfx
	build/host/wet --dma-reentry build/modules/KENTAUR.llfx
	build/host/wet --dma-convergence build/modules/KENTAUR.llfx
	build/host/wet --spillover build/modules/KENTAUR.llfx
	build/host/wet --dma-return build/modules/KENTAUR.llfx
	build/host/wet --dma-scene build/modules/KENTAUR.llfx
	build/host/wet --resident-scenes build/modules/KENTAUR.llfx
	build/host/wet --retained-bypass web/modules/pedal-effects-v1/optical-vibe.llfx
	build/host/wet --dma-walk build/modules/KENTAUR.llfx
	build/host/wet --usb-admission build/modules/KENTAUR.llfx
	build/host/wet --parallel-usb build/modules/KENTAUR.llfx
	build/host/wet --split-merge build/modules/KENTAUR.llfx
	build/host/wet --chain-screens build/modules/KENTAUR.llfx $(TEST_MISTRESS)
	build/host/wet --replace-module build/modules/KENTAUR.llfx $(WET_FIXTURE)
	build/host/wet --library-update build/modules/KENTAUR.llfx
	build/host/wet --preset-reclaim build/modules/KENTAUR.llfx
	build/host/wet build/modules/KENTAUR.llfx $(TEST_MISTRESS) $(WET_FIXTURE) build/modules/pedal-effects/ritmik-amp.llfx home

# Standalone 48 kHz pedal effects. Each manifest has a matching C entry.
PEDAL_FX := modules/pedal-effects
PEDAL_LLFX := $(patsubst $(PEDAL_FX)/%.json,build/modules/pedal-effects/%.llfx,$(filter-out %.ui.json,$(wildcard $(PEDAL_FX)/*.json)))

.PHONY: pedal-effects pedal-effects-test
pedal-effects-test: nebelmaschine-test schwarzloch-test ritmik-test glitschmaschine-test equalizers-test cab-open-test
	python3 tests/pi32_calls.py
	python3 tests/pedal_effects.py

pedal-effects: $(PEDAL_LLFX) pitschmaschine nebelmaschine schwarzloch glitschmaschine cab equalizers

build/modules/pedal-effects/%.llfx: $(PEDAL_FX)/%.json $(PEDAL_FX)/%.c $(wildcard $(PEDAL_FX)/*.h) sdk/llfx/build.py sdk/llfx/llfx.h
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

# A sidecar changes the packed image even when no C file changed.
$(foreach ui,$(wildcard $(PEDAL_FX)/*.ui.json),$(eval build/modules/pedal-effects/$(notdir $(ui:.ui.json=.llfx)): $(ui)))
build/modules/pedal-effects/di-console.llfx build/modules/pedal-effects/wah.llfx: sdk/llfx/eq_svf.h
build/modules/pedal-effects/classic-fuzz.llfx: sdk/llfx/attack.h
build/modules/pedal-effects/volume.llfx: sdk/llfx/volume.h
build/modules/pedal-effects/platform.llfx: $(PEDAL_FX)/ritmik-amp/tone.h sdk/llfx/calibration.h
build/modules/pedal-effects/pitschlock.llfx: $(PEDAL_FX)/polyharm/yin.h modules/ettorebox/math.h
.PHONY: platform-test
platform-test: build/modules/pedal-effects/platform.llfx
	python3 tests/platform_amp.py
	node tests/platform_library.mjs

.PHONY: bass-operator-test
bass-operator-test: build/modules/pedal-effects/bass-operator.llfx
	mkdir -p build/host
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -DLLFX_SAMPLE_RATE=48000 -DLLFX_HEADROOM=1 -Isdk/llfx tests/bass_operator.c -lm -o build/host/bass-operator
	build/host/bass-operator

.PHONY: pitschlock-test pitschbend-test pitschlens-test
pitschlock-test:
	mkdir -p build/host
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -DLLFX_SAMPLE_RATE=48000 -DLLFX_HEADROOM=1 -Isdk/llfx tests/pitschlock.c -lm -o build/host/pitschlock
	build/host/pitschlock

pitschbend-test pitschlens-test: %-test:
	mkdir -p build/host
	python3 sdk/llfx/build.py archive/llfx/$*/source/$*.json archive/llfx/$*/source/$*.c build/host/$*.llfx
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -DLLFX_SAMPLE_RATE=48000 -DLLFX_HEADROOM=1 -Isdk/llfx tests/$*.c -lm -o build/host/$*
	build/host/$*

build/modules/pedal-effects/usbmaschine.llfx: sdk/llfx/aux_audio.h sdk/llfx/midi.h

build/modules/pedal-effects/reverse-delay.llfx: modules/digital-delay/side.h sdk/llfx/levels.h
$(addprefix build/modules/pedal-effects/,ddly.llfx nietzsche-dly.llfx palindrom-dly.llfx): sdk/llfx/levels.h
$(addprefix build/modules/pedal-effects/,chorus-ensemble.llfx flanger.llfx ddly.llfx): $(PEDAL_FX)/lfo-random.h

POLYHARM_SRC := $(PEDAL_FX)/polyharm
pedal-effects: build/modules/pedal-effects/polyharm.llfx

build/modules/pedal-effects/polyharm.llfx: $(POLYHARM_SRC)/module.json $(POLYHARM_SRC)/polyharm.c $(POLYHARM_SRC)/yin.h $(PEDAL_FX)/pitch-grains.h $(PEDAL_FX)/dsp.h modules/ettorebox/math.h sdk/llfx/build.py sdk/llfx/llfx.h $(POLYHARM_SRC)/module.ui.json
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

NEBEL_SRC := $(PEDAL_FX)/nebelmaschine
.PHONY: nebelmaschine nebelmaschine-test
nebelmaschine: build/modules/pedal-effects/nebelmaschine.llfx

build/modules/pedal-effects/nebelmaschine.llfx: $(NEBEL_SRC)/module.json $(NEBEL_SRC)/gx_engine.c $(NEBEL_SRC)/gx_engine.h $(PEDAL_FX)/dsp.h sdk/llfx/build.py sdk/llfx/llfx.h sdk/llfx/levels.h $(NEBEL_SRC)/module.ui.json
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

nebelmaschine-test: nebelmaschine
	python3 tests/nebelmaschine.py

.PHONY: nebelmaschine-host-test
nebelmaschine-host-test: m8-test nebelmaschine schwarzloch cab-ir build/modules/pedal-effects/poly-pitch-st.llfx
	$(CC) $(M6_MODEL) -Dllfx_process=pitch_process -DLLFX_SAMPLE_RATE=48000 -c $(PEDAL_FX)/poly-pitch-st.c -o build/host/pitch.o
	$(CC) $(M6_MODEL) -Dllfx_process=cab_open_process -DLLFX_SAMPLE_RATE=48000 -c $(CAB_OPEN_SRC)/cab.c -o build/host/cab-open.o
	$(CC) $(M6_MODEL) -Dllfx_process=schwarzloch_process -DLLFX_SAMPLE_RATE=48000 -DLLFX_HEADROOM=1 -c $(SCHWARZLOCH_SRC)/schwarzloch.c -o build/host/schwarzloch.o
	$(CC) $(M6_MODEL) -DLLFX_SAMPLE_RATE=48000 -DLLFX_SNAPSHOT_BYTES=32 -c $(NEBEL_SRC)/gx_engine.c -o build/host/nebel.o
	$(CC) $(M6_MODEL) -DTEST_NEBEL -DTEST_PITCH_CHAIN -DTEST_SCHWARZLOCH -DTEST_AMP_CHAIN -DCOMPUTE_CAB_TEST=1 -DCOMPUTE_M7=1 -DCOMPUTE_ADAPTIVE=1 -DCOMPUTE_WET=1 -DLLFX_SAMPLE_RATE=48000 $(M6_AUDIO) build/host/nebel.o $(PEDAL_FX)/cab-ir/head.c $(PEDAL_FX)/cab-ir/tail.c build/host/pitch.o build/host/cab-open.o build/host/schwarzloch.o build/host/ritmik.o build/host/mistress.o build/host/sync-delay.o build/host/wet-delay.o tests/wet.c -lm -o build/host/nebelmaschine-host
	build/host/nebelmaschine-host build/modules/pedal-effects/nebelmaschine.llfx build/modules/pedal-effects/poly-pitch-st.llfx build/modules/cab/CAB-IR.llfx build/modules/cab/Atlanta.llir build/modules/pedal-effects/schwarzloch.llfx

SCHWARZLOCH_SRC := $(PEDAL_FX)/schwarzloch
.PHONY: schwarzloch schwarzloch-test
schwarzloch: build/modules/pedal-effects/schwarzloch.llfx

build/modules/pedal-effects/schwarzloch.llfx: $(SCHWARZLOCH_SRC)/module.json $(SCHWARZLOCH_SRC)/schwarzloch.c $(PEDAL_FX)/dsp.h sdk/llfx/build.py sdk/llfx/llfx.h sdk/llfx/levels.h $(SCHWARZLOCH_SRC)/module.ui.json
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

schwarzloch-test: schwarzloch
	python3 tests/schwarzloch.py

.PHONY: schwarzloch-host-test
schwarzloch-host-test: m8-test schwarzloch cab-ir
	$(CC) $(M6_MODEL) -Dllfx_process=schwarzloch_process -DLLFX_SAMPLE_RATE=48000 -DLLFX_HEADROOM=1 -c $(SCHWARZLOCH_SRC)/schwarzloch.c -o build/host/schwarzloch.o
	$(CC) $(M6_MODEL) -DTEST_SCHWARZLOCH -DTEST_AMP_CHAIN -DCOMPUTE_CAB_TEST=1 -DCOMPUTE_M7=1 -DCOMPUTE_ADAPTIVE=1 -DCOMPUTE_WET=1 -DLLFX_SAMPLE_RATE=48000 $(M6_AUDIO) modules/kentaur/kentaur.c modules/pedal-effects/cab-ir/head.c modules/pedal-effects/cab-ir/tail.c build/host/schwarzloch.o build/host/ritmik.o build/host/mistress.o build/host/sync-delay.o build/host/wet-delay.o tests/wet.c -lm -o build/host/schwarzloch-host
	build/host/schwarzloch-host build/modules/pedal-effects/schwarzloch.llfx build/modules/KENTAUR.llfx build/modules/pedal-effects/ritmik-amp.llfx build/modules/cab/CAB-IR.llfx build/modules/cab/Atlanta.llir

EQ_SRC := $(PEDAL_FX)/eq
EQ_LLFX := $(patsubst $(EQ_SRC)/%.json,build/modules/pedal-effects/%.llfx,$(filter-out %.ui.json,$(wildcard $(EQ_SRC)/*.json)))
.PHONY: equalizers equalizers-test
equalizers: $(EQ_LLFX)

$(EQ_LLFX): build/modules/pedal-effects/%.llfx: $(EQ_SRC)/%.json $(EQ_SRC)/%.c $(EQ_SRC)/equalizer.h $(PEDAL_FX)/dsp.h sdk/llfx/eq_svf.h sdk/llfx/three_band_eq.h sdk/llfx/build.py sdk/llfx/llfx.h
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

build/modules/pedal-effects/three-band-eq.llfx: $(EQ_SRC)/three-band-eq.ui.json

equalizers-test: build/modules/pedal-effects/three-band-eq.llfx
	python3 tests/equalizers.py
	python3 tests/three_band_eq.py

RITMIK_SRC := $(PEDAL_FX)/ritmik-amp
.PHONY: ritmik-amp ritmik-test
ritmik-amp: build/modules/pedal-effects/ritmik-amp.llfx

build/modules/pedal-effects/ritmik-amp.llfx: $(RITMIK_SRC)/module.json $(RITMIK_SRC)/amp.c $(wildcard $(RITMIK_SRC)/*.h) sdk/llfx/build.py sdk/llfx/llfx.h $(RITMIK_SRC)/module.ui.json
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

ritmik-test: ritmik-amp
	python3 tests/ritmik_amp.py

PITSCH_SRC := $(PEDAL_FX)/pitschmaschine
.PHONY: pitschmaschine
pitschmaschine: build/modules/pedal-effects/pitschmaschine.llfx
build/modules/pedal-effects/pitschmaschine.llfx: $(PITSCH_SRC)/module.json $(PITSCH_SRC)/module.ui.json $(PITSCH_SRC)/pitschmaschine.c $(PITSCH_SRC)/classic.h $(PEDAL_FX)/pitch-ramp.h $(POLYHARM_SRC)/yin.h $(PEDAL_FX)/pitch-grains.h sdk/llfx/attack.h $(PEDAL_FX)/dsp.h sdk/llfx/llfx.h sdk/llfx/build.py
	python3 sdk/llfx/build.py $< $(PITSCH_SRC)/pitschmaschine.c $@

.PHONY: pitschmaschine-test
pitschmaschine-test: pitschmaschine m8-test
	$(MAKE) sequence-host-test

.PHONY: sequence-host-test
sequence-host-test: pitschmaschine
	mkdir -p build/host
	python3 tools/gains.py > build/host/gains.inc
	python3 tools/usb_filter.py > build/host/usb_coeff.inc
	$(CC) $(M6_MODEL) -Dllfx_process=mistress_process -DLLFX_SAMPLE_RATE=48000 -c modules/mistress/mistress.c -o build/host/mistress.o
	$(CC) $(M6_MODEL) -Dllfx_process=sync_delay -c modules/digital-delay/delay.c -o build/host/sync-delay.o
	$(CC) $(M6_MODEL) -Dllfx_process=digital_delay_process -DLLFX_WET_FRAMES=64 -c modules/digital-delay/delay.c -o build/host/wet-delay.o
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Isdk/llfx -DLLFX_SAMPLE_RATE=48000 -DLLFX_SNAPSHOT_BYTES=32 tests/pitschmaschine_dsp.c -lm -o build/host/pitsch-dsp
	build/host/pitsch-dsp build/modules/pedal-effects/pitschmaschine.llfx
	$(CC) $(M6_MODEL) -DLLFX_SAMPLE_RATE=48000 -DLLFX_SNAPSHOT_BYTES=32 -c $(PITSCH_SRC)/pitschmaschine.c -o build/host/pitschmaschine.o
	$(CC) $(M6_MODEL) -DTEST_PITSCH -DCOMPUTE_M7=1 -DCOMPUTE_ADAPTIVE=1 -DCOMPUTE_WET=1 -DLLFX_SAMPLE_RATE=48000 $(M6_AUDIO) build/host/pitschmaschine.o build/host/mistress.o build/host/sync-delay.o build/host/wet-delay.o tests/wet.c -lm -o build/host/pitschmaschine
	build/host/pitschmaschine build/modules/pedal-effects/pitschmaschine.llfx
	python3 tests/module_ui.py build/host/ui-probe.llfx
	build/host/pitschmaschine --ui-probe build/host/ui-probe.llfx
	build/host/pitschmaschine --sequence32 build/host/sequence32.llfx
	for n in 2 5 7 10 32; do build/host/pitschmaschine --graph build/host/graph$$n.llfx || exit 1; done
	node tests/graph.mjs

GLITSCH_SRC := $(PEDAL_FX)/glitschmaschine
.PHONY: glitschmaschine glitschmaschine-test
glitschmaschine: build/modules/pedal-effects/glitschmaschine.llfx
build/modules/pedal-effects/glitschmaschine.llfx: $(GLITSCH_SRC)/module.json $(GLITSCH_SRC)/glitschmaschine.c sdk/llfx/build.py sdk/llfx/llfx.h sdk/llfx/levels.h $(GLITSCH_SRC)/module.ui.json
	python3 sdk/llfx/build.py $< $(GLITSCH_SRC)/glitschmaschine.c $@
glitschmaschine-test: glitschmaschine
	python3 tests/glitschmaschine.py

.PHONY: glitschmaschine-host-test
glitschmaschine-host-test: m8-test glitschmaschine cab-ir
	$(CC) $(M6_MODEL) -DLLFX_SAMPLE_RATE=48000 -DLLFX_SNAPSHOT_BYTES=32 -DLLFX_HEADROOM=1 -c $(GLITSCH_SRC)/glitschmaschine.c -o build/host/glitschmaschine.o
	$(CC) $(M6_MODEL) -DCOMPUTE_GLITSCH_TEST=1 -DTEST_AMP_CHAIN=1 -DCOMPUTE_CAB_TEST=1 -DCOMPUTE_M7=1 -DCOMPUTE_ADAPTIVE=1 -DCOMPUTE_WET=1 -DLLFX_SAMPLE_RATE=48000 $(M6_AUDIO) build/host/glitschmaschine.o modules/pedal-effects/cab-ir/head.c modules/pedal-effects/cab-ir/tail.c build/host/ritmik.o build/host/mistress.o build/host/sync-delay.o build/host/wet-delay.o tests/wet.c -lm -o build/host/glitschmaschine
	build/host/glitschmaschine build/modules/pedal-effects/glitschmaschine.llfx build/modules/pedal-effects/ritmik-amp.llfx build/modules/cab/CAB-IR.llfx build/modules/cab/Atlanta.llir

# Standalone ABI 1.3 LLFX and shared 48 kHz impulse library.
.PHONY: cab cab-test cab-ir
cab: cab-open cab-ir cabinet

CABINET_SRC := $(PEDAL_FX)/cabinet
.PHONY: cabinet cabinet-test
cabinet: build/modules/cab/CABINET.llfx

build/modules/cab/CABINET.llfx: $(CABINET_SRC)/module.json $(CABINET_SRC)/cabinet.c $(CABINET_SRC)/module.ui.json $(CABINET_SRC)/bank.h $(PEDAL_FX)/dsp.h sdk/llfx/build.py sdk/llfx/llfx.h
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

cabinet-test: cabinet
	mkdir -p build/host
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Isdk/llfx -DLLFX_SAMPLE_RATE=48000 -DLLFX_HEADROOM=1 tests/cabinet.c -lm -o build/host/cabinet
	build/host/cabinet
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Isdk/llfx -DLLFX_SAMPLE_RATE=48000 -DLLFX_HEADROOM=1 tests/cabinet_bank.c -lm -o build/host/cabinet-bank
	build/host/cabinet-bank

CAB_IR_SRC := $(PEDAL_FX)/cab-ir
CAB_IR_NAMES := Atlanta 212modern 1960A 1960V Recto SVT
CAB_IR_BANK := $(addprefix build/modules/cab/,$(addsuffix .llir,$(CAB_IR_NAMES)))
cab-ir: build/modules/cab/CAB-IR.llfx $(CAB_IR_BANK)

build/modules/cab/CAB-IR.llfx: $(CAB_IR_SRC)/module.json $(CAB_IR_SRC)/head.c $(wildcard $(CAB_IR_SRC)/*.h $(CAB_IR_SRC)/*.json $(CAB_IR_SRC)/*.c) sdk/llfx/build.py sdk/llfx/llfx.h sdk/llfx/wet.h
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

$(CAB_IR_BANK) &: $(addprefix $(CAB_IR_SRC)/irs/,$(addsuffix .wav,$(CAB_IR_NAMES))) sdk/llfx/ir.py Makefile
	set -e; slot=0; for ir in $(CAB_IR_NAMES); do \
	    python3 sdk/llfx/ir.py --slot $$slot $(CAB_IR_SRC)/irs/$$ir.wav build/modules/cab/$$ir.llir; \
	    slot=$$((slot + 1)); \
	done

CAB_OPEN_SRC := $(PEDAL_FX)/cab-open
.PHONY: cab-open cab-open-test
cab-open: build/modules/cab/CAB-OPEN.llfx

build/modules/cab/CAB-OPEN.llfx: $(CAB_OPEN_SRC)/module.json $(CAB_OPEN_SRC)/cab.c $(CAB_OPEN_SRC)/voicings.h $(PEDAL_FX)/dsp.h sdk/llfx/build.py sdk/llfx/llfx.h
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

cab-open-test: cab-open ritmik-amp build/modules/pedal-effects/poly-pitch-st.llfx
	python3 tests/cab_open.py
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Isdk/llfx -DLLFX_SAMPLE_RATE=48000 tests/cab_recording.c modules/pedal-effects/cab-open/cab.c -o build/host/cab-recording
	build/host/cab-recording

cab-test: cab-ir cab-open-test cabinet-test
	python3 tests/cab.py
	node tests/cab_transport.mjs

.PHONY: transpose-test
transpose-test: build/modules/pedal-effects/transpose.llfx
	mkdir -p build/host
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Isdk/llfx -DLLFX_SAMPLE_RATE=48000 -DLLFX_HEADROOM=1 tests/transpose.c -lm -o build/host/transpose
	build/host/transpose

.PHONY: pitch-test
pitch-test: m7-test cab-open $(addprefix build/modules/pedal-effects/,poly-pitch-st.llfx polyharm.llfx poly-octave.llfx)
	$(CC) $(M6_MODEL) -Dllfx_process=pitch_process -DLLFX_SAMPLE_RATE=48000 -c $(PEDAL_FX)/poly-pitch-st.c -o build/host/pitch.o
	$(CC) $(M6_MODEL) -Dllfx_process=cab_open_process -DLLFX_SAMPLE_RATE=48000 -c $(CAB_OPEN_SRC)/cab.c -o build/host/cab-open.o
	$(CC) $(M6_MODEL) -Dllfx_process=polyharm_process -DLLFX_SAMPLE_RATE=48000 -c $(POLYHARM_SRC)/polyharm.c -o build/host/polyharm.o
	$(CC) $(M6_MODEL) -DTEST_PITCH_CHAIN -DTEST_POLYHARM -DTEST_AMP_CHAIN -DCOMPUTE_M7=1 -DCOMPUTE_ADAPTIVE=1 -DCOMPUTE_WET=1 -DLLFX_SAMPLE_RATE=48000 build/host/polyharm.o build/host/pitch.o build/host/cab-open.o build/host/ritmik.o $(M6_AUDIO) modules/kentaur/kentaur.c build/host/mistress.o build/host/sync-delay.o build/host/wet-delay.o tests/wet.c -lm -o build/host/pitch-chain
	build/host/pitch-chain build/modules/KENTAUR.llfx build/modules/pedal-effects/ritmik-amp.llfx build/modules/cab/CAB-OPEN.llfx build/modules/pedal-effects/poly-pitch-st.llfx build/modules/pedal-effects/polyharm.llfx
	python3 tests/pitch_performance.py
	python3 tests/polyharm.py

.PHONY: cab-host-test
cab-host-test: m8-test cab-ir
	python3 -c 'import sys; sys.path.insert(0,"sdk/llfx"); from ir import encode; t=[0.]*8192; t[0],t[511],t[512],t[-1]=1,.25,.5,.125; open("build/host/edges.llir","wb").write(encode(t,0,"Edges"))'
	$(CC) $(M6_MODEL) -DTEST_AMP_CHAIN -DCOMPUTE_CAB_TEST=1 -DCOMPUTE_M7=1 -DCOMPUTE_ADAPTIVE=1 -DCOMPUTE_WET=1 -DLLFX_SAMPLE_RATE=48000 build/host/ritmik.o $(M6_AUDIO) modules/kentaur/kentaur.c modules/pedal-effects/cab-ir/head.c modules/pedal-effects/cab-ir/tail.c build/host/mistress.o build/host/sync-delay.o build/host/wet-delay.o tests/wet.c -lm -o build/host/cab-host
	build/host/cab-host build/modules/cab/CAB-IR.llfx $(WET_FIXTURE) build/host/edges.llir 0 duplex
	build/host/cab-host build/modules/cab/CAB-IR.llfx $(WET_FIXTURE) build/host/edges.llir 0
	build/host/cab-host build/modules/cab/CAB-IR.llfx $(WET_FIXTURE) build/host/edges.llir 1
	build/host/cab-host build/modules/cab/CAB-IR.llfx $(WET_FIXTURE) build/host/edges.llir 0 build/modules/KENTAUR.llfx build/modules/pedal-effects/ritmik-amp.llfx

.PHONY: abi14-test
abi14-test: m8-test ritmik-test
	$(CC) $(M6_MODEL) -DCOMPUTE_ABI14_TEST=1 -DCOMPUTE_M7=1 -DCOMPUTE_ADAPTIVE=1 -DCOMPUTE_WET=1 -DLLFX_SAMPLE_RATE=48000 $(M6_AUDIO) $(RITMIK_SRC)/amp.c build/host/mistress.o build/host/sync-delay.o build/host/wet-delay.o tests/wet.c -lm -o build/host/abi14
	build/host/abi14 build/modules/pedal-effects/ritmik-amp.llfx

ETTORE_SRC := modules/ettorebox
ETTORE_PACKAGES := $(patsubst $(ETTORE_SRC)/%.json,build/modules/ettorebox/%.llfx,$(filter-out %.ui.json,$(wildcard $(ETTORE_SRC)/*.json)))
.PHONY: output-volume-test m12-unified
m12-unified:
	sh tools/build.sh m12-unified
	python3 tests/package.py build/m12-unified

output-volume-test: m12-unified
	python3 tests/output_volume.py
	python3 tests/nam.py "$$(python3 tools/build_artifacts.py build/m12-unified)" --gain-only

.PHONY: ettorebox ettorebox-test ettorebox-archive-test
pedal-effects: ettorebox
ettorebox: $(ETTORE_PACKAGES)

build/modules/ettorebox/%.llfx: $(ETTORE_SRC)/%.json $(ETTORE_SRC)/%.c $(wildcard $(ETTORE_SRC)/*.h) sdk/llfx/volume.h modules/digital-delay/side.h sdk/llfx/build.py sdk/llfx/llfx.h
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

ettorebox-test:
	python3 tests/ettorebox.py

ettorebox-archive-test:
	python3 tests/ettorebox.py --archived

ifeq ($(WITH_COMPUMULATOR),1)
check: compumulator-test
endif

.PHONY: compumulator compumulator-test compumulator-example
compumulator:
	tools/compumulator.sh build

compumulator-test: m8 m12-unified build/modules/pedal-effects/polyharm.llfx
	python3 tests/compumulator.py $(M8_DIR) build/m12-unified

.PHONY: compumulator-flash-test
compumulator-flash-test: m8
	python3 tests/compumulator_flash.py "$$(python3 tools/build_artifacts.py $(M8_DIR))"

compumulator-example: m8
	tools/compumulator.sh run --mode strict --firmware "$$(python3 tools/build_artifacts.py $(M8_DIR))" \
	    --module build/modules/DIGITAL-DELAY-TEMPO.llfx --scenario tools/compumulator/scenarios/wet.json

ORANGE_SRC := $(PEDAL_FX)/orange-squeezer
pedal-effects: build/modules/pedal-effects/orange-squeezer.llfx
build/modules/pedal-effects/orange-squeezer.llfx: $(ORANGE_SRC)/module.json $(ORANGE_SRC)/orange.c $(PEDAL_FX)/dsp.h sdk/llfx/build.py sdk/llfx/llfx.h $(ORANGE_SRC)/module.ui.json
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

HARMONIK_SRC := $(PEDAL_FX)/harmonik-fuzz
pedal-effects: build/modules/pedal-effects/harmonik-fuzz.llfx
build/modules/pedal-effects/harmonik-fuzz.llfx: $(HARMONIK_SRC)/module.json $(HARMONIK_SRC)/harmonik-fuzz.c $(HARMONIK_SRC)/fit.h sdk/llfx/calibration.h $(PEDAL_FX)/dsp.h sdk/llfx/build.py sdk/llfx/llfx.h $(HARMONIK_SRC)/module.ui.json
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

AMPERE_SRC := $(PEDAL_FX)/ampere-distortion
pedal-effects: build/modules/pedal-effects/AMPERE-DISTORTION-v2.llfx
build/modules/pedal-effects/AMPERE-DISTORTION-v2.llfx: $(AMPERE_SRC)/module.json $(AMPERE_SRC)/ampere-distortion.c $(AMPERE_SRC)/core.h $(AMPERE_SRC)/calibrated.h sdk/llfx/build.py sdk/llfx/llfx.h sdk/llfx/calibration.h $(AMPERE_SRC)/module.ui.json
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

BEHSWERK_SRC := $(PEDAL_FX)/behswerk
pedal-effects: build/modules/pedal-effects/behswerk.llfx
build/modules/pedal-effects/behswerk.llfx: $(BEHSWERK_SRC)/module.json $(BEHSWERK_SRC)/behswerk.c $(BEHSWERK_SRC)/tone.h $(BEHSWERK_SRC)/module.ui.json sdk/llfx/calibration.h sdk/llfx/build.py sdk/llfx/llfx.h
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

TOMMY_SRC := $(PEDAL_FX)/tommy-od
pedal-effects: build/modules/pedal-effects/tommy-od.llfx
build/modules/pedal-effects/tommy-od.llfx: $(TOMMY_SRC)/module.json $(TOMMY_SRC)/tommy-od.c $(TOMMY_SRC)/core.h $(TOMMY_SRC)/tommy_cal.h sdk/llfx/calibration.h sdk/llfx/build.py sdk/llfx/llfx.h $(TOMMY_SRC)/module.ui.json
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

STIMM_SRC := $(PEDAL_FX)/stimmaschine
pedal-effects: build/modules/pedal-effects/stimmaschine.llfx
build/modules/pedal-effects/stimmaschine.llfx: $(STIMM_SRC)/module.json $(STIMM_SRC)/stimmaschine.c $(STIMM_SRC)/phones.h sdk/llfx/attack.h $(PEDAL_FX)/dsp.h sdk/llfx/llfx.h sdk/llfx/build.py $(STIMM_SRC)/module.ui.json
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

.PHONY: stutter-attack-test
stutter-attack-test:
	mkdir -p build/host
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -DLLFX_SAMPLE_RATE=48000 -Isdk/llfx tests/stutter_attack.c -o build/host/stutter-attack
	build/host/stutter-attack

STUTTER_SRC := $(PEDAL_FX)/stutter
pedal-effects: build/modules/pedal-effects/stutter.llfx
build/modules/pedal-effects/stutter.llfx: $(STUTTER_SRC)/module.json $(STUTTER_SRC)/stutter.c sdk/llfx/attack.h $(PEDAL_FX)/dsp.h sdk/llfx/volume.h sdk/llfx/llfx.h sdk/llfx/build.py $(STUTTER_SRC)/module.ui.json
	python3 sdk/llfx/build.py $< $(STUTTER_SRC)/stutter.c $@

.PHONY: nam
nam: web/modules/pedal-effects-v1/NAM-DUAL.llfx
build/modules/nam-engine.bin: modules/nam/module.json modules/nam/nam.c modules/nam/kernels.inc modules/nam/post_eq.h modules/pedal-effects/dsp.h sdk/llfx/build.py sdk/llfx/llfx.h sdk/llfx/volume.h modules/nam/module.ui.json
	python3 sdk/llfx/build.py modules/nam/module.json modules/nam/nam.c $@
web/modules/pedal-effects-v1/NAM-DUAL.llfx: build/modules/nam-engine.bin modules/nam/reference.namb modules/nam/build.mjs web/nam.js
	node modules/nam/build.mjs $< $@

.PHONY: nam-test
nam-test: m12-unified
	python3 tests/nam.py "$$(python3 tools/build_artifacts.py build/m12-unified)"

QUAD_SRC := $(PEDAL_FX)/quadramaschine
pedal-effects: build/modules/pedal-effects/quadramaschine.llfx
build/modules/pedal-effects/quadramaschine.llfx: $(QUAD_SRC)/v1.json $(QUAD_SRC)/quadramaschine.c $(PEDAL_FX)/pitch-grains.h $(PEDAL_FX)/polyharm/yin.h $(PEDAL_FX)/dsp.h modules/ettorebox/math.h sdk/llfx/llfx.h sdk/llfx/build.py $(QUAD_SRC)/v1.ui.json
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

.PHONY: quadramaschine-test
quadramaschine-test: build/modules/pedal-effects/quadramaschine.llfx
	mkdir -p build/host
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -DLLFX_SAMPLE_RATE=48000 -DLLFX_HEADROOM=1 -Isdk/llfx tests/quadramaschine.c -lm -o build/host/quadramaschine
	build/host/quadramaschine
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Isdk/llfx tests/multirate_delay.c -lm -o build/host/multirate-delay
	build/host/multirate-delay
	node tests/delay_readouts.mjs
	node tests/quadramaschine_tables.mjs

.PHONY: stimmaschine-degrade-test
stimmaschine-degrade-test: build/modules/pedal-effects/stimmaschine.llfx
	mkdir -p build/host
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -DLLFX_SAMPLE_RATE=48000 -Isdk/llfx tests/stimmaschine_degrade.c -lm -o build/host/stimmaschine-degrade
	build/host/stimmaschine-degrade

MIDIMASCHINE_SRC := $(PEDAL_FX)/midimaschine
build/modules/pedal-effects/midimaschine.llfx: $(MIDIMASCHINE_SRC)/module.json $(MIDIMASCHINE_SRC)/midimaschine.c $(MIDIMASCHINE_SRC)/pitch.h $(MIDIMASCHINE_SRC)/note.h sdk/llfx/llfx.h sdk/llfx/midi.h modules/ettorebox/math.h sdk/llfx/build.py $(MIDIMASCHINE_SRC)/module.ui.json
	python3 sdk/llfx/build.py $< $(MIDIMASCHINE_SRC)/midimaschine.c $@

.PHONY: midimaschine-test
midimaschine-test:
	mkdir -p build/host
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Isdk/llfx tests/midimaschine.c -lm -o build/host/midimaschine-test
	build/host/midimaschine-test
	node tests/delay_readouts.mjs

ZERFALL_SRC := $(PEDAL_FX)/zerfallmaschine
.PHONY: zerfallmaschine
pedal-effects: zerfallmaschine
zerfallmaschine: build/modules/pedal-effects/zerfallmaschine.llfx
build/modules/pedal-effects/zerfallmaschine.llfx: $(ZERFALL_SRC)/module.json $(ZERFALL_SRC)/zerfallmaschine.c modules/ettorebox/math.h sdk/llfx/build.py sdk/llfx/llfx.h sdk/llfx/levels.h sdk/llfx/multirate_delay.h
	python3 sdk/llfx/build.py $< $(ZERFALL_SRC)/zerfallmaschine.c $@

.PHONY: gain-staging-test
gain-staging-test: m12-unified
	python3 tests/gain_staging.py "$$(python3 tools/build_artifacts.py build/m12-unified)" "$$(mktemp -d)/capture"

STRECKWERK_SRC := modules/pedal-effects/streckwerk
STRECKWERK_LLFX := build/modules/pedal-effects/STRECKWERK.llfx

.PHONY: streckwerk streckwerk-test
streckwerk: $(STRECKWERK_LLFX)

$(STRECKWERK_LLFX): $(STRECKWERK_SRC)/module.json $(STRECKWERK_SRC)/streckwerk.c $(STRECKWERK_SRC)/module.ui.json modules/pedal-effects/dsp.h sdk/llfx/llfx.h sdk/llfx/build.py
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

streckwerk-test: streckwerk
	python3 tests/streckwerk.py $(STRECKWERK_LLFX)

# STEREOTOOL: synchronous, zero-latency stereo utility.
STEREOTOOL_SRC := $(PEDAL_FX)/stereotool
STEREOTOOL_LLFX := build/modules/pedal-effects/stereotool.llfx
.PHONY: stereotool stereotool-test
pedal-effects: stereotool
stereotool: $(STEREOTOOL_LLFX)
$(STEREOTOOL_LLFX): $(STEREOTOOL_SRC)/module.json $(STEREOTOOL_SRC)/stereotool.c sdk/llfx/build.py sdk/llfx/llfx.h
	python3 sdk/llfx/build.py $< $(word 2,$^) $@
stereotool-test: stereotool
	python3 tests/stereotool.py $(STEREOTOOL_LLFX)

# SC-02MASCHINE: independent alpha effect; same state layout as STIMMASCHINE.
SC02_SRC := $(PEDAL_FX)/sc-02maschine
pedal-effects: build/modules/pedal-effects/sc-02maschine.llfx
build/modules/pedal-effects/sc-02maschine.llfx: $(SC02_SRC)/module.json $(SC02_SRC)/sc-02maschine.c $(SC02_SRC)/phones.h sdk/llfx/attack.h $(PEDAL_FX)/dsp.h sdk/llfx/llfx.h sdk/llfx/build.py $(SC02_SRC)/module.ui.json
	python3 sdk/llfx/build.py $< $(word 2,$^) $@

# Unified integration uses local originals. No factory data is redistributed.
.PHONY: unified-test
unified-test:
	@test -f "$(FW)" && test -f "$(ZIP)" || { echo "Set FW to BlackBox V20 FWSC and ZIP to M-EFCS"; exit 1; }
	sh tools/build.sh m12-pair
	python3 tests/package.py build/m12-unified
	python3 tests/package.py build/m12-modern
	python3 tools/stage_firmware.py --check
	python3 tests/nor_services.py
	node tests/installer.mjs
	@set -e; emu=$$(tools/compumulator.sh build | tail -1); test -x "$$emu"; \
	    STOCK_FOCUSED=1 node tests/stock.mjs "$(FW)" "$(ZIP)" "$$emu"; \
	    node tests/unified.mjs "$$emu" "$(FW)"
	node tests/universal.mjs
	python3 tests/unified_browser.py

.PHONY: spl2-test
spl2-test: m7-test
	$(CC) $(M6_MODEL) -Dllfx_process=dma_probe_process -c tests/fixtures/minimum-dma/pass.c -o build/host/dma-probe.o
	python3 sdk/llfx/build.py tests/fixtures/spl2/module.json tests/fixtures/spl2/head.c build/host/spl2.llfx
	$(CC) $(M6_MODEL) -DCOMPUTE_SPL2_TEST=1 -DFX_SPL2=1 -DCOMPUTE_M7=1 -DCOMPUTE_ADAPTIVE=1 -DCOMPUTE_WET=1 -DLLFX_SAMPLE_RATE=48000 $(M6_AUDIO) modules/kentaur/kentaur.c tests/fixtures/spl2/head.c tests/fixtures/spl2/worker.c build/host/dma-probe.o build/host/mistress.o build/host/sync-delay.o build/host/wet-delay.o tests/wet.c -lm -o build/host/spl2
	python3 tools/llfx_inventory.py build/host/spl2 --spl2 build/host/spl2.llfx
	python3 tools/llfx_inventory.py build/host/spl2 --effect-menu
	node tests/abi15.mjs build/host/spl2
	build/host/spl2 --effect-menu archive/llfx/ritmik-amp/RITMIK-AMP-v6.llfx
	python3 sdk/llfx/build.py tests/fixtures/ui-refs/module.json tests/fixtures/minimum-dma/pass.c build/host/ui-refs.llfx
	build/host/spl2 --effect-menu build/host/ui-refs.llfx
	build/host/spl2 --ui-storage build/host/ui-refs.llfx
	node tests/ui_refs.mjs
	build/host/spl2 --menu-update web/modules/pedal-effects-v1/KENTAUR.llfx
	node tests/spl2.mjs
	python3 sdk/llfx/build.py tests/fixtures/minimum-dma/static.json tests/fixtures/minimum-dma/pass.c build/host/dma-static.llfx
	python3 sdk/llfx/build.py tests/fixtures/minimum-dma/conditional.json tests/fixtures/minimum-dma/pass.c build/host/dma-conditional.llfx
	build/host/spl2 --minimum-dma build/host/dma-static.llfx build/host/dma-conditional.llfx
	node tests/minimum_dma.mjs

.PHONY: lib6-store-test
lib6-store-test: $(SNAPSHOT32_FIXTURE)
	python3 tests/abi16.py
	mkdir -p build/host
	python3 tools/gains.py > build/host/gains.inc
	python3 tools/usb_filter.py > build/host/usb_coeff.inc
	$(CC) $(M6_MODEL) -Dllfx_process=mistress_process -DLLFX_SAMPLE_RATE=48000 -c modules/mistress/mistress.c -o build/host/store-mistress.o
	$(CC) $(M6_MODEL) -Dllfx_process=digital_delay_process -DLLFX_WET_FRAMES=64 -c modules/digital-delay/delay.c -o build/host/store-wet-delay.o
	$(CC) $(M6_MODEL) -DCOMPUTE_M7=1 -DCOMPUTE_UNIFIED=1 -O1 -DCOMPUTE_LIB6=1 -DCOMPUTE_ADAPTIVE=1 -DCOMPUTE_WET=1 -DLLFX_SAMPLE_RATE=48000 \
	    -ffunction-sections -fdata-sections -Wl,--gc-sections $(M6_AUDIO) modules/kentaur/kentaur.c build/host/store-mistress.o build/host/store-wet-delay.o tests/lib6_store.c -lm -o build/host/lib6-store
	build/host/lib6-store
	build/host/lib6-store --resume

.PHONY: lib6-writers
lib6-writers:
	mkdir -p build/lib6-test
	set -eu; for modern in 0 1; do for reverse in 0 1; do \
	  mode=up; model=v4; if [ "$$reverse" = 1 ]; then mode=down; fi; if [ "$$modern" = 1 ]; then model=modern; fi; \
	  $(CC) -O2 -DCOMPUTE_UNIFIED=1 -DCOMPUTE_M6=1 -DCOMPUTE_STOCK=2 -DFROM_V20=0 \
	    -DCOMPUTE_MODERN=$$modern -DCOMPUTE_SERVICE_LIB6=1 -DCOMPUTE_SERVICE_V3=1 -DCOMPUTE_SERVICE_V4=1 \
	    -DFROM_LIB6=$$reverse -DCOMPUTE_LIB6=$$reverse -DCOMPUTE_DUAL=$$reverse -DMODEL_PROFILE=$$modern \
	    tests/backup_usb.c -o build/lib6-test/$$mode$$model; \
	done; done
