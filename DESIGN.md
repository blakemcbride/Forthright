# Forthright: design

Draft 8, 2026-12-31. Forthright is a Forth-like language with typed values and
named locals. All five phases and
namespaces are built; see sections 6 to 11. `MANUAL.md` is a short user
manual, and `manual/` has the full one in LaTeX (`make manual`, `make manual-check`).

## 1. Goals

- Keep what is good about Forth: a stack, small words, an interactive
  prompt, a one-pass compiler, and an implementation one person can understand.
- Named parameters and local variables that hold a value of any type.
- Integers, floats and strings as ordinary values, with one `+` for numbers.
- Standard C11 only, except that `dir.c` uses POSIX or Windows to list
  directories and can be switched off: no compiler extensions, no assembly, no native code
  generation.
- Mistakes give a clear error message, not a crash.

**Not goals:** running existing Forth source, matching native-code speed, or
direct access to raw memory.

## 2. The language

### Words, parameters and locals

```forth
: hypot { a b | sum -- c }
    a a *  b b *  +  -> sum
    sum sqrt ;

3 4.5 hypot .
```

- Names before `|` are parameters, taken from the stack. The last name is the
  top of the stack.
- Names between `|` and `--` are extra locals, which start as `nil`.
- Names after `--` are documentation, but their *number* is checked when the
  word returns. Leave out `--` for a word with a variable number of results.
- A local's name pushes its value. `-> name` stores into it.
- The declaration is optional. Without it, the word is a classic Forth word,
  and `dup`, `swap`, `over`, `rot` and `drop` all still exist.
- A word can call itself by name.
- `( ... )` and `\` are comments, as in Forth.

### Values

| Type | Example | Notes |
|---|---|---|
| integer | `42` | 64-bit signed |
| float | `4.5` `1e6` | C `double` |
| string | `"hello"` | immutable, UTF-8 bytes, length stored |
| array | `[ 1 2.5 "x" ]` | mutable, mixed types, shared by reference |
| word | `' hypot` | run it with `execute` |
| nil | `nil` | no value |

### Arithmetic

- Integer with integer gives an integer. If either is a float, the result is a
  float.
- `/` on two integers truncates, as in C. Division by zero is an error for
  integers.
- Integer overflow is an error, not a silent wrap.
- `+` does not join strings; `&` does. `"1" 2 +` is an error.
- True is -1 and false is 0, so `and`, `or` and `not` work on both flags and
  bits. `0`, `0.0` and `nil` count as false; everything else is true.

### Control flow

```forth
n 0 < if "negative" else "ok" then print

begin  n 0 >  while  n 1 - -> n  repeat

0 10 for i  i .  next          \ 0 through 9; i is a local
```

These also work at the prompt, not only inside a definition.

### Globals

```forth
0 var count
count 1 + -> count
```

Globals read and store exactly like locals, so there is no `@` or `!`.

### Errors

`' word catch` runs a word and pushes `nil` if it succeeded, or an error
message if it failed. `throw` raises an error. An uncaught error prints the
message and a trace of words and line numbers, then returns to the prompt.

## 3. Implementation

### Cells

```c
typedef struct {
    uint32_t tag;              /* T_NIL, T_INT, T_FLOAT, T_WORD, T_STR, T_ARR */
    union {
        int64_t  i;
        double   f;
        uint32_t word;         /* index into the word table */
        Obj     *obj;          /* reference-counted string or array */
    } u;
} Cell;
```

A cell is 16 bytes on typical machines. Nothing may depend on that size.

### Stacks

| Stack | Holds |
|---|---|
| data | cells being worked on |
| locals | one frame of cells per active word |
| return | C structs: return position, word, start of the locals frame |

On entry, parameters move from the data stack to the locals stack. This is a
move, so no reference counts change. On exit, the frame is released. Keeping
the return stack separate means user code cannot corrupt it.

### Compiled code

- Each word compiles to an array of `uint32_t`: an opcode followed by its
  operands. Numbers are stored in the code itself; string
  literals are in a table belonging to the word.
- Code contains indexes, never pointers.
- The inner interpreter is one `switch` in a loop. That is the fastest dispatch
  that is dependable in Standard C.
- Text at the prompt is compiled to a temporary word, run and discarded.

### Speed

- `ADD` tests for two integers first, then floats, then reports an error.
- Common sequences become one instruction: push two locals, local plus
  constant, store to local, compare and branch. The compiler never merges
  across a branch target.
- Stack room is checked once on word entry and on each backward jump, using the
  word's worst case. Only underflow is checked per instruction.

### Memory

- Strings and arrays are reference counted and freed immediately.
- Releasing nested arrays uses a work list, not C recursion, so deep nesting
  cannot overflow the C stack.
- **Known limit:** an array that contains itself, directly or indirectly, is
  never freed. A cycle collector could be added later.

### Dictionary

A hash table maps names to word indexes. Redefining a word affects only later
code, as in Forth. `defer` gives a word that can be pointed elsewhere later.

### C interface

`src/forthright.h` is the whole public interface; see section 9.

- All state is in `VM`; there are no global variables. A program can use
  several VMs, each from one thread at a time.
- Primitives return an error code. `longjmp` is not used.
- Built-in and user-supplied primitives use the same interface.

### Source files

| File | Contents |
|---|---|
| `value.c` | cells, strings, arrays, reference counts |
| `compile.c` | scanner, compiler, instruction merging |
| `run.c` | inner interpreter, errors, traces |
| `dict.c` | word table |
| `space.c` | listing, erasing and saving namespaces |
| `image.c` | the binary file |
| `dir.c` | listing directories |
| `doc.c` | kept comments and `help` |
| `prims.c` | math, logic and I/O primitives |
| `data.c` | strings and arrays |
| `text.c` | searching, splitting, formatting, sorting |
| `files.c` | files, keyboard input, time, random numbers |
| `api.c`, `forthright.h` | the C interface |
| `embed.c` | build tool that puts `lib.fr` inside the library |
| `main.c` | prompt and script runner |
| `lib.fr` | words written in the language itself |

## 4. Build order

1. **Core:** cells, stacks, integers, floats, words, parameters, locals,
   control flow, prompt. *Then benchmark, before going further.*
2. **Data:** strings, arrays, globals, reference counting.
3. **Errors:** `catch`, `throw`, traces with line numbers.
4. **Extension:** C interface, `defer`, and words that run at compile time
   (`immediate`, `postpone`), so users can add their own syntax.
5. **Library:** files, string functions, documentation.

**Benchmark:** recursive Fibonacci, a nested loop and a float loop, compared
with Lua, pForth and Gforth. The target is no more than twice Lua's time. If
the core misses it, revisit the cell and instruction design at that point.

**Testing:** a script of expected results per phase, also run under the address
and undefined-behavior sanitizers. Build with GCC and Clang using
`-std=c11 -pedantic -Wall -Wextra`.

## 5. Decisions

Blake accepted the draft choices on 2026-12-31, and chose the name Forthright.

| # | Question | Draft choice | Alternative |
|---|---|---|---|
| 1 | Integer overflow | error | wrap, or switch to float |
| 2 | `7 2 /` | 3 | 3.5, with a separate integer divide |
| 3 | Raw memory (`@`, `!`, `allot`) | left out | add a byte-buffer type later |
| 4 | Arrays | shared by reference | copied on assignment |
| 5 | Name of the language | Forthright | |

## 6. Phase 1 results

Working: integers, floats, `nil`, word references, words, parameters, locals,
all control flow, `exit`, comments, the prompt and the script runner.

Details settled while building:

- Names are case-sensitive.
- `not` flips every bit, so it is only a logical "not" for true (-1) and
  false (0). For other values use `0=` (added in phase 5).
- An error clears the stacks and abandons the current line or definition.
- `for` takes integers only.
- Copy cells with the `COPY` macro inside the interpreter, never by struct
  assignment. Struct assignment stalled the processor and made the loop test
  2.7 times slower.

Benchmarks, best user time in seconds, GCC 16 `-O2`, i9-14900KF:

| Test | This | Lua 5.4.8 | This / Lua |
|---|---|---|---|
| recursive Fibonacci (35) | 0.196 | 0.310 | 0.63 |
| nested integer loop (10^8 steps) | 0.705 | 0.559 | 1.26 |
| Mandelbrot, floats | 0.728 | 0.946 | 0.77 |

The target of twice Lua's time is met. pForth took 0.47 on Fibonacci and was
stopped at 15 seconds on the loop. Gforth is not installed and was not tested.

## 7. Phase 2 results

Added: strings, arrays, globals and reference counting.

| Word | Stack | Meaning |
|---|---|---|
| `[ ... ]` | -- array | collect everything pushed in between |
| `at` | seq i -- x | element; for a string, the byte as an integer |
| `put` | x array i -- | replace an element |
| `push` | x array -- | add at the end |
| `pop` | array -- x | remove from the end |
| `len` | seq -- n | elements, or bytes |
| `slice` | seq from to -- seq | `to` is not included |
| `&` | a b -- c | join two strings or two arrays into a new one |
| `array` | n x -- array | n copies of x |
| `copy` | array -- array | new array, same elements |
| `join` | array sep -- s | one string from an array of strings |
| `str` | x -- s | any value to text |
| `num` | s -- n | text to a number, or `nil` |
| `chr` | n -- s | one-byte string |
| `type` | x -- s | name of the type |
| `print` | x -- | a string without quotes; `.` shows quotes |
| `var` | x -- | `0 var count` creates a global |

Details settled while building:

- Indexes start at 0. String lengths and indexes count bytes, not characters.
- `=` compares strings by content, but arrays by identity. `<` and the rest
  order strings by byte value.
- Escapes in strings: `\n \t \" \\ \xHH`. A string ends on its own line.
- `var` is not allowed inside a definition.
- One string is limited to 2^28 bytes and one array to 2^28 elements.
- Building long text with repeated `&` copies it each time. Push the pieces
  onto an array and `join` them instead.

Benchmarks, taken while the machine was busy with other work, so only the
ratios mean much:

| Test | This | Lua 5.4.8 | This / Lua |
|---|---|---|---|
| recursive Fibonacci | 0.247 | 0.393 | 0.63 |
| nested integer loop | 1.019 | 0.591 | 1.72 |
| Mandelbrot | 0.955 | 0.988 | 0.97 |
| prime sieve, arrays | 0.355 | 0.368 | 0.96 |
| building text | 0.242 | 0.573 | 0.42 |

Run alternately on the same busy machine, the phase 2 build used about 10-20%
more cycles than phase 1 on the integer loop. Section 8 has idle figures.

## 8. Phase 3 results

Added: `catch`, `throw`, and traces with file and line numbers.

```
lib.fr:2: division by zero
  in half
  called from go (app.fr:3)
  called from app.fr:4
```

- `x throw` accepts any value, not only a string. `catch` hands that value back.
- `nil throw` does nothing, so `' word catch throw` passes an error on.
- `catch` catches every error, including stack overflow and endless recursion.
- After a caught error:
  - If the word was declared, its parameters are gone and each declared result
    is `nil`. The stack depth is the same as after success.
  - For any other word, the depth is what it was before the word ran, but the
    values there may have changed.
- An error that is caught and thrown again is traced from the second `throw`.
- Long traces show the first 10 callers and the last 3.
- Built-in words do not appear in traces.
- A word may declare at most 255 results.
- `catch` is a small compiled word whose frame marks where to resume, so words
  that do not use it pay nothing. It does not use C recursion.

Benchmarks on a quieter machine:

| Test | This | Lua 5.4.8 | This / Lua |
|---|---|---|---|
| recursive Fibonacci | 0.209 | 0.309 | 0.68 |
| nested integer loop | 0.749 | 0.561 | 1.34 |
| Mandelbrot | 0.831 | 0.932 | 0.89 |
| prime sieve, arrays | 0.269 | 0.264 | 1.02 |
| building text | 0.137 | 0.383 | 0.36 |

Processor cycles on the integer loop, in billions: phase 1 4.0, phase 2 5.2,
phase 3 4.2. The code for that loop did not change, so the swings probably
come from how the compiler lays out the interpreter.

## 9. Phase 4 results

Added: the C interface, `defer`, and words that run at compile time.

### C interface

`make` builds `libforthright.a`; a program includes `src/forthright.h` and links with
`-lm`. `examples/embed.c` is a complete example (`make example`).

```c
static int fahrenheit(VM *vm)               /* c -- f */
{
    double c;
    if (vm_get_float(vm, 1, &c))
        return -1;
    vm_drop(vm, 1);
    return vm_push_float(vm, c * 9 / 5 + 32);
}
...
vm_register(vm, "fahrenheit", fahrenheit);
vm_eval(vm, "20 fahrenheit . cr\n");
```

- A word written in C may call back with `vm_call` or `vm_eval`. Errors and
  traces pass through it.
- Calls from C back into the language may nest 100 deep.
- Every public and internal name in the library starts with `vm_`.
- **Known limit:** if memory runs out while compiling, the library ends the
  program. Running out for a string or array is an ordinary error.

### defer

```forth
defer odd?
: even? { n -- f }  n 0 = if -1 else n 1 - odd?  then ;
: odd   { n -- f }  n 0 = if 0  else n 1 - even? then ;
' odd -> odd?
```

It is set with `->`, like everything else. Calling one that is not set is an
error.

### Extending the compiler

| Word | Meaning |
|---|---|
| `immediate` | the word just defined runs while its user is being compiled |
| `postpone x` | in such a word: do what `x` does in source, at that time |
| `literal` | x -- ; compile code that pushes x |
| `parse-name` | -- s ; the next word on the source line |
| `evaluate` | s -- ; compile the text into the current word, or run it |

```forth
: unless  0 postpone literal  postpone =  postpone if ; immediate
: f { n }  n unless "zero" else "not zero" then print ;

: ++ { | n }  parse-name -> n  n " 1 + -> " & n & evaluate ; immediate
: g { x -- y }  ++ x  x ;
```

- `immediate` acts at once, so the word can be used later on the same line.
- An error in an immediate word is traced to the word, followed by
  `while compiling file:line`.
- The built-in syntax words (`if`, `for`, `->` and so on) cannot be redefined,
  but `postpone` works on them. `:` cannot be postponed; use `evaluate`.

Speed is unchanged from phase 3 (0.35 to 1.39 times Lua's time).

## 10. Phase 5 results

Added: files, `include`, keyboard input, text words, sorting, random numbers,
words applied to arrays (`map`, `filter` and so on), script arguments, and the
manual. Section 13 of `MANUAL.md` lists every word.

- `lib.fr` holds the words written in the language. The build turns it into a C
  array, so a program needs no extra files. Its words count as built in: errors
  are blamed on the code that used them.
- `./forthright file arg ...` now runs one file with arguments. Use `include` to load
  more files.
- A line is compiled before it runs, so words from an `include` can be used from
  the next line on.
- `upper` and `lower` change only A to Z.
- `make test` also runs every example in the manual.
- `make CC=clang B=build-clang test` builds and tests with another compiler.

Speed: 0.34 to 1.40 times Lua's time. Start-up takes under 1 ms.

## 11. Namespaces

Section 12 of the manual describes them. Blake's requirements: any number of
dictionaries, always name the other namespace, no imports or exports, private by
default. Accepted 2026-12-31: `public` after the definition, public globals are
read-only elsewhere, public deferred words can be set.

- There is one hash table; its key is the namespace and the name.
- Names are resolved and privacy is checked while compiling, so there is no
  cost at run time.
- Namespaces are flat.
- Redefining a word makes a new one, which is private until marked `public`.
- `vm_register` with a plain name adds a word visible everywhere;
  `"space:name"` adds a public word to that namespace. `vm_call` follows the
  same privacy rule as source code.

### Saving, erasing and kept comments

Blake's requirements: save, load or erase one namespace as text; save and load
all of them as one portable binary file; list them with their size; comments that
stay with a word or global.

- Each word keeps its source text, so the text file has definitions as typed. A
  word whose definition took values from the stack is refused, because its text
  alone would not give the same word.
- The text file has words in the order they were defined. An older definition is
  included if a later word used it.
- Erasing takes the names away and frees what nothing can reach. Words, values,
  the stacks and running words count as uses. Numbers of freed words are not
  used again.
- `erase-all` erases every namespace, empties the stack and returns to `main`.
- The binary file has compiled code, with words given by name or place and
  numbers lowest byte first. It keeps shared arrays and circles. Loading checks all
  code that the interpreter would trust, then changes everything at once.
  `IMAGE_VERSION` in `image.c` must go up when the instructions change.
- Loading replaces the namespaces in the file and leaves others alone.
- Saved files are recognized by how they start, not by name. `rename-file` never
  replaces a file, whatever the system would do.
- `\\` is a comment that is kept. It belongs to the word being defined or the last
  one defined, the same rule as `public`.

## 12. Version number

The version is `FORTHRIGHT_VERSION` in `forthright.h`; `forthright --version` shows
it. Each series of bug fixes raises it by one: 1.0, 1.1, 1.2. The number is also in
`manual/forthright.tex` (rebuild the PDF) and `windows/forthright.manifest`, and
`make test` fails if they differ. `IMAGE_VERSION` is separate.

## 13. Possible next steps

- A table type (look up a value by key). Today that takes a search through an
  array.
- Freeing arrays that contain themselves.
- An error instead of ending the program when memory runs out while compiling.
- Reading large files piece by piece. Today a file is read whole.
