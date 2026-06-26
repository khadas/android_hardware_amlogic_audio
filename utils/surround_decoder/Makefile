# Copyright (C) 2026 Amlogic Corporation.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

CC      = gcc
CFLAGS  = -O2 -Wall -Wextra -std=c99 -pedantic
LDFLAGS = -lm

SDEC_SRCS = surround_decoder.c \
            surround_layout.c \
            surround_matrix_builder.c \
            surround_process.c

SDEC_HDRS = surround_decoder.h \
            surround_layout.h \
            surround_matrix_builder.h \
            surround_decoder_internal.h

WRAPPER_SRCS = aml_audio_sdec_wrapper.c
WRAPPER_HDRS = aml_audio_sdec_wrapper.h

.PHONY: all test bench clean html pdf

all: test_surround_decoder bench_surround_decoder

test_surround_decoder: test_surround_decoder.c $(SDEC_SRCS) $(SDEC_HDRS)
	$(CC) $(CFLAGS) -o test_surround_decoder \
	    test_surround_decoder.c $(SDEC_SRCS) $(LDFLAGS)

bench_surround_decoder: bench_surround_decoder.c $(SDEC_SRCS) $(SDEC_HDRS)
	$(CC) $(CFLAGS) -o bench_surround_decoder \
	    bench_surround_decoder.c $(SDEC_SRCS) $(LDFLAGS)

test: test_surround_decoder
	./test_surround_decoder

bench: bench_surround_decoder
	./bench_surround_decoder

clean:
	rm -f test_surround_decoder bench_surround_decoder *.o

html:
	@echo "Open SURROUND_DECODER_ALGORITHM.html in a browser."
	@test -f SURROUND_DECODER_ALGORITHM.html

pdf:
	@chmod +x gen_pdf.sh 2>/dev/null || true
	./gen_pdf.sh
