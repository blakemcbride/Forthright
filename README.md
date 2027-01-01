# Forthright

A small Forth-like language with named parameters, local variables, and values
that know their type. It is written in Standard C, with no dependencies.

Forthright was designed by Blake McBride. Its home is
<https://github.com/blakemcbride/Forthright>.

```forth
: hypotenuse { a b -- c }       \\ The longest side of a right triangle.
    a a *  b b * +  sqrt ;

3 4 hypotenuse .                \ => 5.0
```

Forthright keeps what is good about Forth: a stack, short words, a prompt where
you try things as you go, and an implementation one person can read. It fixes
what makes Forth hard to use:

- **Named parameters and locals.** They hold any type of value. There is no need
  to keep track of stack positions, though `dup`, `swap` and the others are there.
- **Typed values.** Integers, floats, strings, arrays, words and `nil`. The same
  `+` works for integers and floats, and adding a string is an error, not garbage.
- **Clear errors.** A mistake gives a message with the file, the line and the
  calls that led there. Programs can catch errors. There is no raw memory access.
- **Automatic memory.** Strings and arrays are freed when nothing uses them.
- **Namespaces.** Words are private unless marked `public`.
- **Saved work.** Save a namespace as source text, or everything as one binary
  file. Erase one namespace, or clear the whole system. List,
  rename and delete the saved files from the prompt.
- **Built-in help.** A comment that starts with `\\` stays with its word, and
  `help name` shows it.

It is not a standard Forth and does not run existing Forth programs. An appendix
of the manual lists the differences.

## Building

You need a C11 compiler and `make`:

```sh
git clone https://github.com/blakemcbride/Forthright.git
cd Forthright
make
make test
```

This makes the program `forthright` and the library `libforthright.a`. To use
another compiler: `make CC=clang B=build-clang test`.

It is developed and tested on Linux with GCC and Clang. For Windows, see
[`Windows.md`](Windows.md): the Windows program passes all tests under Wine, but
has not been tried on Windows itself. The source generates no machine code and
uses no compiler extensions, so it should build elsewhere too. Only listing
directories needs more than Standard C; on a system with neither POSIX nor
Windows, add `-DNO_DIRECTORIES` to `CFLAGS`, and everything else works.

## Running

| Command | Does |
|---|---|
| `./forthright` | starts the prompt; `bye` leaves it |
| `./forthright file.fr a b` | runs a file with arguments |
| `./forthright -` | runs standard input |
| `./forthright --version` | shows the version |

## A few examples

Strings and arrays are ordinary values:

```forth
: initial { s -- s }  s 0 1 slice ;
: initials { name -- s }  name " " split  ' initial map  "" join ;

"Grace Brewster Hopper" initials print cr       \ => GBH
```

Loops have named counters, and work at the prompt too:

```forth
1 4 for row
    1 4 for col  row col * str 4 pad-left print  next cr
next
\ =>    1   2   3
\ =>    2   4   6
\ =>    3   6   9
```

Errors can be caught. `catch` leaves `nil` if there was none:

```forth
: share { total people -- each }  total people / ;

12 4 ' share catch . .          \ => nil 3
12 0 ' share catch print cr     \ => division by zero
```

Each namespace has its own names:

```forth
namespace geometry
: square { n -- n }  n n * ;                    \ private
: area { r -- a }  r square 3.14159 * ; public

namespace main
2 geometry:area .               \ => 12.56636
```

## Using it from C

The interpreter is a library with a small interface, in
[`src/forthright.h`](src/forthright.h). A program can run source text, call
words, and add words written in C. See [`examples/embed.c`](examples/embed.c);
`make example` builds and runs it.

## Speed

Forthright is an interpreter. `make bench` compares it with regular
Python (CPython), which must be installed. On one Linux machine, against Python
3.14 (below 1 is faster than Python):

| Benchmark | Time relative to Python |
|---|---|
| recursive calls | 0.41 |
| simple loop | 0.33 |
| Mandelbrot set | 0.40 |
| prime sieve | 0.67 |
| text handling | 1.32 |

## Documentation

- [`MANUAL.md`](MANUAL.md): a short manual.
- [`manual/forthright.pdf`](manual/forthright.pdf): the full tutorial and
  reference, laid out for double-sided printing. `make manual` builds it from
  the LaTeX source.
- [`DESIGN.md`](DESIGN.md): how it works, and why.

## Tests

| Command | Does |
|---|---|
| `make test` | runs the language and C interface tests, and the examples in this file and `MANUAL.md` |
| `make check` | runs them with the address and undefined-behavior sanitizers |
| `make windows-test` | builds the Windows program with `zig` and tests it with Wine |
| `make manual-check` | runs the examples in the full manual (needs Python 3) |

## License

BSD 2-Clause. Copyright (c) 2026 Blake McBride. See [`LICENSE`](LICENSE).
