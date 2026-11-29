# SPDX-License-Identifier: Apache-2.0
CC ?= clang

.PHONY: all test test-sanitizers hygiene clean

hygiene:
	python3 scripts/check_hygiene.py

all:
	$(MAKE) -C plugins/cb1-hdr CC=$(CC) SINK=generic all
	$(MAKE) -C plugins/cb1-hdr CC=$(CC) SINK=xring-o1 all

test:
	$(MAKE) -C plugins/cb1-hdr CC=$(CC) SINK=generic test
	$(MAKE) -C plugins/cb1-hdr CC=$(CC) SINK=xring-o1 test

test-sanitizers:
	$(MAKE) -C plugins/cb1-hdr CC=$(CC) SINK=generic test-sanitizers
	$(MAKE) -C plugins/cb1-hdr CC=$(CC) SINK=xring-o1 test-sanitizers

clean:
	$(MAKE) -C plugins/cb1-hdr clean
