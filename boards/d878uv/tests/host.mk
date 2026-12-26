# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# This board's host tests, included by tests/host/Makefile and run from there. HERE is this directory, read while the
# file is included; recipes use $< (the test, first) and $^ instead, which keep the paths they were given
HERE := $(dir $(lastword $(MAKEFILE_LIST)))

# The keypad matrix and PF3's shared sense line (keypad.h)
TESTS   += d878uvKeypadTest
d878uvKeypadTest: $(HERE)d878uvKeypadTest.c $(HERE)../keypad.h
	$(CC) $(CFLAGS) -I$(dir $<).. -Wshadow -o $@ $(filter %.c,$^)

run-boards:: d878uvKeypadTest
	./d878uvKeypadTest

# The calibration block's parser (cal878.h)
TESTS   += d878uvCalTest
d878uvCalTest: $(HERE)d878uvCalTest.c $(HERE)../cal878.h
	$(CC) $(CFLAGS) -I$(dir $<).. -Wshadow -o $@ $(filter %.c,$^)

run-boards:: d878uvCalTest
	./d878uvCalTest

# The LED's colors on their pins (leds.h)
TESTS   += d878uvLedTest
d878uvLedTest: $(HERE)d878uvLedTest.c $(HERE)../leds.h
	$(CC) $(CFLAGS) -I$(dir $<).. -I$(dir $<)../../../hal -Wshadow -o $@ $(filter %.c,$^)

run-boards:: d878uvLedTest
	./d878uvLedTest

# The receive front end's tuning voltage (rxtune.h)
TESTS   += d878uvRxTuneTest
d878uvRxTuneTest: $(HERE)d878uvRxTuneTest.c $(HERE)../rxtune.h
	$(CC) $(CFLAGS) -I$(dir $<).. -Wshadow -o $@ $(filter %.c,$^)

run-boards:: d878uvRxTuneTest
	./d878uvRxTuneTest

# The volume knob and its controls (volume.h)
TESTS   += d878uvVolumeTest
d878uvVolumeTest: $(HERE)d878uvVolumeTest.c $(HERE)../volume.h
	$(CC) $(CFLAGS) -I$(dir $<).. -Wshadow -o $@ $(filter %.c,$^)

run-boards:: d878uvVolumeTest
	./d878uvVolumeTest

# DMR's carrier threshold per band (carrier.h)
TESTS   += d878uvCarrierTest
d878uvCarrierTest: $(HERE)d878uvCarrierTest.c $(HERE)../carrier.h
	$(CC) $(CFLAGS) -I$(dir $<).. -Wshadow -o $@ $(filter %.c,$^)

run-boards:: d878uvCarrierTest
	./d878uvCarrierTest

# The transmit guard (txguard.h)
TESTS   += d878uvTxGuardTest
d878uvTxGuardTest: $(HERE)d878uvTxGuardTest.c $(HERE)../txguard.h
	$(CC) $(CFLAGS) -I$(dir $<).. -Wshadow -o $@ $(filter %.c,$^)

run-boards:: d878uvTxGuardTest
	./d878uvTxGuardTest

# The family's PA gate (boards/anytone_family/pa_gate.h), with the cases its first board measured
TESTS   += d878uvPaGateTest
d878uvPaGateTest: $(HERE)d878uvPaGateTest.c $(HERE)../../anytone_family/pa_gate.h
	$(CC) $(CFLAGS) -I$(dir $<)../../anytone_family -Wshadow -o $@ $(filter %.c,$^)

run-boards:: d878uvPaGateTest
	./d878uvPaGateTest

# The bench step runner's logic (bench_steps.h)
TESTS   += d878uvBenchStepsTest
d878uvBenchStepsTest: $(HERE)d878uvBenchStepsTest.c $(HERE)../bench_steps.h
	$(CC) $(CFLAGS) -I$(dir $<).. -Wshadow -o $@ $(filter %.c,$^)

run-boards:: d878uvBenchStepsTest
	./d878uvBenchStepsTest

# The AT1846S's GPIO words, receive and transmit (rf_gpio.h)
TESTS   += d878uvRfGpioTest
d878uvRfGpioTest: $(HERE)d878uvRfGpioTest.c $(HERE)../rf_gpio.h
	$(CC) $(CFLAGS) -I$(dir $<).. -I$(dir $<)../../../drivers -Wshadow -o $@ $(filter %.c,$^)

run-boards:: d878uvRfGpioTest
	./d878uvRfGpioTest

# FM transmit on the AT1846S (rf_fm_tx.h)
TESTS   += d878uvFmTxTest
d878uvFmTxTest: $(HERE)d878uvFmTxTest.c $(HERE)../rf_fm_tx.h
	$(CC) $(CFLAGS) -I$(dir $<).. -Wshadow -o $@ $(filter %.c,$^)

run-boards:: d878uvFmTxTest
	./d878uvFmTxTest

# The transmit power from the calibration (cal878.h, cal878_dac)
TESTS   += d878uvTxPowerTest
d878uvTxPowerTest: $(HERE)d878uvTxPowerTest.c $(HERE)../cal878.h
	$(CC) $(CFLAGS) -I$(dir $<).. -Wshadow -o $@ $(filter %.c,$^)

run-boards:: d878uvTxPowerTest
	./d878uvTxPowerTest
