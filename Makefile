# Another compiler:  make CC=clang B=build-clang test
CC      = gcc
CFLAGS  = -std=c11 -pedantic -Wall -Wextra -O2
B       = build

LIB     = compile run dict space image doc dir prims value data api text files
LIBOBJ  = $(LIB:%=$(B)/%.o) $(B)/lib.o
HEADERS = src/vm.h src/forthright.h

all: forthright libforthright.a

# The products are made in $(B) and copied here.
forthright: build/forthright
	cp build/forthright $@
libforthright.a: build/libforthright.a
	cp build/libforthright.a $@

$(B)/forthright: $(B)/main.o $(B)/libforthright.a
	$(CC) $(CFLAGS) -o $@ $(B)/main.o $(B)/libforthright.a -lm

$(B)/libforthright.a: $(LIBOBJ)
	rm -f $@
	ar rcs $@ $(LIBOBJ)

$(B)/%.o: src/%.c $(HEADERS) | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<

# The words in lib.fr are built into the library.
$(B)/lib.o: $(B)/lib.c
	$(CC) $(CFLAGS) -c -o $@ $(B)/lib.c
$(B)/lib.c: src/lib.fr $(B)/embed
	$(B)/embed < src/lib.fr > $@
$(B)/embed: src/embed.c | $(B)
	$(CC) $(CFLAGS) -o $@ src/embed.c

$(B)/api-test: tests/api.c $(B)/libforthright.a $(HEADERS)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/api.c $(B)/libforthright.a -lm

$(B):
	mkdir -p $@

test: $(B)/forthright $(B)/api-test
	$(B)/api-test
	sh tests/run.sh $(B)/forthright
	sh tests/manual.sh $(abspath $(B))/forthright

# The same tests under the address and undefined-behavior sanitizers.
check:
	ASAN_OPTIONS=allocator_may_return_null=1 $(MAKE) B=build/check \
	    CFLAGS="$(CFLAGS) -g -fsanitize=address,undefined -fno-sanitize-recover" test

example: $(B)/libforthright.a
	$(CC) $(CFLAGS) -Isrc -o $(B)/example examples/embed.c $(B)/libforthright.a -lm
	$(B)/example

bench: forthright
	bash bench/run.sh

# A Windows program, made on another system.  It is tested with Wine:
#   make windows windows-test
# WINCC must accept a resource file; zig does.
WINCC = zig cc -target x86_64-windows-gnu
W     = build/windows
WINSRC = $(LIB:%=src/%.c) $(B)/lib.c

windows: $(W)/forthright.exe $(W)/api-test.exe
$(W)/forthright.exe: src/main.c $(WINSRC) $(HEADERS) windows/forthright.rc windows/forthright.manifest
	mkdir -p $(W)
	$(WINCC) $(CFLAGS) -o $@ src/main.c $(WINSRC) windows/forthright.rc
$(W)/api-test.exe: tests/api.c $(WINSRC) $(HEADERS)
	mkdir -p $(W)
	$(WINCC) $(CFLAGS) -Isrc -o $@ tests/api.c $(WINSRC)
windows-test: windows
	sh tests/wine.sh $(W)

# The printed manual: manual/forthright.pdf.  Needs LaTeX.
manual:
	$(MAKE) -C manual

# Run every example in it.  Needs Python 3.
manual-check: all
	$(MAKE) -C manual check

clean:
	rm -rf build forthright libforthright.a

.PHONY: all test check example bench manual manual-check windows windows-test clean
