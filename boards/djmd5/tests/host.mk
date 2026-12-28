# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# This board's host tests, included by tests/host/Makefile and run from there. HERE is this directory, read while the
# file is included; recipes use $< (the test, first) and $^ instead, which keep the paths they were given
HERE := $(dir $(lastword $(MAKEFILE_LIST)))

# The receive front end's tuning voltage, and this radio's correction on it (rxtune.h)
TESTS   += djmd5RxTuneTest
djmd5RxTuneTest: $(HERE)djmd5RxTuneTest.c $(HERE)../rxtune.h
	$(CC) $(CFLAGS) -I$(dir $<).. -Wshadow -o $@ $(filter %.c,$^)

run-boards:: djmd5RxTuneTest
	./djmd5RxTuneTest
