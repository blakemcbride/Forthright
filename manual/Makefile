# make         build forthright.pdf (needs LaTeX with latexmk)
# make check   run every example in the manual (needs Python 3)

CC     = gcc
CFLAGS = -std=c11 -pedantic -Wall -Wextra -O2

forthright.pdf: forthright.tex $(wildcard chapters/*.tex) $(wildcard examples/*)
	latexmk -pdf -interaction=nonstopmode -halt-on-error -outdir=build forthright.tex
	cp build/forthright.pdf $@

check:
	$(MAKE) -C .. all
	python3 check.py ../forthright
	mkdir -p build
	$(CC) $(CFLAGS) -I../src -o build/host examples/host.c ../libforthright.a -lm
	build/host | diff examples/host.out -
	@echo "manual: the C example is correct"

clean:
	rm -rf build

.PHONY: check clean
