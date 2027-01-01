# Forthright user manual

Forthright is a small stack language in the style of Forth, with named
parameters, local variables, namespaces, and values that know their type.

This is the short version. The full tutorial and reference manual, for printing,
is `manual/forthright.pdf`.

In the examples, `\ =>` shows what is printed.

## 1. Starting

Build it with `make`. Then:

| Command | Does |
|---|---|
| `./forthright` | starts the prompt; `bye` leaves it |
| `./forthright file.fr a b` | runs a file; `args` is the array `[ "a" "b" ]` |
| `./forthright -` | runs standard input |
| `./forthright --version` | shows the version |

A file may start with a `#!` line.

## 2. The basics

Everything is a word, and words are separated by spaces. A number or string goes
onto the stack. Other words take values from the stack and leave results there.

```forth
2 3 + .                 \ => 5
2 3 + 4 * .             \ => 20
"Hello" print cr        \ => Hello
```

`.` prints the top value and a space. `print` prints it with no space, and
strings without quotes. `cr` starts a new line. `.s` shows the whole stack
without changing it.

`\` starts a comment that runs to the end of the line. `( ... )` is a comment
that can be anywhere. Both need a space after them. Upper and lower case
are different.

## 3. Defining words

`:` starts a definition and `;` ends it. The names in `{ }` are described below.

```forth
: average { a b -- mean }
    a b + 2.0 / ;

3 4 average .           \ => 3.5
```

- Names before `--` are **parameters**. They are taken from the stack; the last
  one is the top.
- Names after `--` describe the results. Only their number matters: the word
  must leave exactly that many, or it is an error.
- Without `--`, the number of results is not checked.

Names after `|` are **local variables**, which start as `nil`. `-> name` stores a
value in a local or a parameter:

```forth
: hypot { a b | sum -- c }
    a a *  b b *  +  -> sum
    sum sqrt ;

3 4 hypot .             \ => 5.0
```

A local can hold a value of any type. A word may call itself by name.

The `{ }` part is optional. Without it, a word works directly on the stack, as in
traditional Forth:

```forth
: square  dup * ;
7 square .              \ => 49
```

Redefining a word does not affect words already compiled with the old one.

## 4. Values

| Type | Written | Notes |
|---|---|---|
| integer | `42` `-7` `0xff` | 64 bits; overflow is an error |
| float | `1.5` `2e10` | |
| string | `"text"` | cannot be changed; `\n` `\t` `\"` `\\` `\xHH` |
| array | `[ 1 "two" ]` | can be changed; shared, not copied |
| word | `' square` | run it with `execute` |
| nil | `nil` | no value |

False is `0`, `0.0` or `nil`. Everything else is true. Comparisons give -1 for
true and 0 for false.

```forth
7 2 / .   7 2.0 / .     \ => 3 3.5
1 1.0 = .               \ => -1
5 type print            \ => integer
```

## 5. Decisions and loops

```forth
: sign { n -- s }
    n 0 < if "negative" else
    n 0 = if "zero" else "positive" then then ;

-5 sign print           \ => negative
```

`for` counts from a start up to, but not including, an end. It names its
counter:

```forth
0 5 for i  i i * .  next        \ => 0 1 4 9 16
```

The other loops:

```forth
: countdown { n }
    begin  n 0 >  while  n .  n 1 - -> n  repeat ;
3 countdown             \ => 3 2 1

: doubles { n }
    begin  n .  n 2 * -> n  n 50 > until ;
10 doubles              \ => 10 20 40
```

`begin ... again` repeats until `exit`, which leaves the word at once. All of
these work at the prompt as well.

## 6. Global variables

```forth
0 var count
: bump  count 1 + -> count ;
bump bump  count .      \ => 2
```

## 7. Strings

```forth
"Ann" "Lee" " " swap & & print cr       \ => Ann Lee
"n = " 5 str & print cr                 \ => n = 5
"a,b,c" "," split .                     \ => [ "a" "b" "c" ]
[ "x" "y" ] "-" join .                  \ => "x-y"
"  padded " trim upper .                \ => "PADDED"
"banana" "nan" find .                   \ => 2
"hello" 1 3 slice .                     \ => "el"
3.14159 2 fixed print cr                \ => 3.14
"12" num 1 + .                          \ => 13
```

`+` is only for numbers. Use `&` to join strings, and `str` to turn a number into
text. `len`, `at`, `find` and `slice` count bytes from 0, so an accented letter
counts as more than one. `chars` gives the characters.

To build a long text, `push` the pieces onto an array and `join` them. That is
much faster than repeated `&`.

## 8. Arrays

```forth
[ 10 20 30 ] var list
list 1 at .             \ => 20
99 list 1 put           \ the value comes first
40 list push
list .                  \ => [ 10 99 30 40 ]
list len .              \ => 4
[ 0 4 for i i i * next ] .      \ => [ 0 1 4 9 ]
```

Storing an array somewhere does not copy it: both places see later changes. Use
`copy` for a separate one. `=` asks whether two arrays are the same array.

`'` gives a word as a value, to apply to each element:

```forth
: square  dup * ;
: even?   2 mod 0= ;
1 6 range ' square map .        \ => [ 1 4 9 16 25 ]
1 6 range ' even? filter .      \ => [ 2 4 ]
1 6 range 0 ' + reduce .        \ => 15
[ "a" "b" ] ' print each cr     \ => ab
[ 3 1 2 ] sort .                \ => [ 1 2 3 ]

: longer? { a b -- f }  a len b len > ;
[ "a" "ccc" "bb" ] ' longer? sort-by .  \ => [ "ccc" "bb" "a" ]
```

An array that contains itself is never freed until the program ends.

## 9. Errors

An error stops the program, or returns to the prompt, and says where it was:

```
report.fr:2: division by zero
  in share
  called from report (report.fr:7)
  called from report.fr:9
```

`catch` runs a word and leaves `nil` if it succeeded, or the error if not.
`throw` raises an error with any value.

```forth
: share { total n -- each }  total n / ;
10 2 ' share catch .s clear     \ => <2> 5 nil
10 0 ' share catch .s clear     \ => <2> nil "division by zero"

: check { age -- }  age 0 < if "bad age" throw then ;
-1 ' check catch print          \ => bad age
```

After an error, each declared result is `nil`, so the stack has the same depth
either way. `nil throw` does nothing, so `' word catch throw` passes an error on.

## 10. Files and input

```forth
"one\ntwo\n" "notes.txt" write-file
"three\n" "notes.txt" append-file
"notes.txt" read-file lines .   \ => [ "one" "two" "three" ]
"notes.txt" delete-file
"notes.txt" file-exists? .      \ => 0
```

`"other.fr" include` runs another source file. Put it on a line of its own: a
line is compiled before it runs, so the new words can be used from the next line
on. File names are relative to the
directory the program was started in. `read-line` reads a line of standard
input, or gives `nil` at the end.

## 11. Extending the language

A word marked `immediate` runs while the word using it is being compiled.
`postpone x` in such a word means "do what `x` would do there".

```forth
: unless  postpone 0= postpone if ; immediate
: test { n }  n unless "zero" else "not zero" then print cr ;
0 test                  \ => zero
```

`parse-name` reads the next word of the source, and `evaluate` compiles text:

```forth
: ++ { | n }  parse-name -> n  n " 1 + -> " & n & evaluate ; immediate
: next-year { age -- age }  ++ age  age ;
41 next-year .          \ => 42
```

`defer` names a word whose action is set later, so two words can call each
other:

```forth
defer odd?
: even? { n -- f }  n 0 = if -1 else n 1 - odd?  then ;
: odd   { n -- f }  n 0 = if 0  else n 1 - even? then ;
' odd -> odd?
10 even? .              \ => -1
```

To use the language from a C program, see `src/forthright.h` and `examples/embed.c`.

## 12. Namespaces

A namespace is a separate dictionary. The same name can be used in several
without conflict. `namespace name` switches to one, creating it if it is new. It
lasts until the next `namespace` or the end of the file. You start in `main`.

```forth
namespace geometry

: square { a -- b }  a a * ;                    \ private
: area { r -- a }  r square 3.14159 * ; public

namespace main

2 geometry:area .       \ => 12.56636
```

- To use a word of another namespace, write `namespace:word`. There is no
  import.
- A word is **private** unless `public` follows its definition. Using a private
  word from elsewhere is an error: `geometry:square is private`.
- A plain name is looked up in the current namespace, then among the built-in
  words. It is never found in another namespace.
- The built-in words are in the namespace `forthright`. If you redefine one, only
  your namespace is affected, and `forthright:min` is still the original.
- A name cannot contain a colon.

`public` works on globals and deferred words too. Other namespaces can read a
public global but not change it; provide a word for that. They can set a public
deferred word.

```forth
namespace counter
0 var count public
: bump  count 1 + -> count ; public

namespace main
counter:bump counter:bump
counter:count .         \ => 2
```

Only the name is private. A namespace can hand one of its private words to
another as a value, for example with `' square map`. In the same way, an
immediate word may `postpone` private words. Text given to `evaluate`, though, is
looked up where it is used, so it needs full names of public words.

A file loaded with `include` goes into the current namespace unless it names its
own. Afterward you are back in the namespace you were in.

At the prompt, `namespace geometry` lets you try its private words.

### Listing, saving and erasing

| Word | Stack | Meaning |
|---|---|---|
| `namespaces` | -- | print each namespace, its number of words and its memory |
| `namespace-list` | -- array | the same as `[ name words bytes ]` for each |
| `save-namespace` | name file -- | write one as source; `include` loads it |
| `erase-namespace` | name -- | remove one; code that uses it keeps working |
| `erase-all` | ... -- | clear the whole system: every namespace and the stack |
| `save-all` | file -- | write all of them to one portable binary file |
| `load-all` | file -- | replace those that are in the file |
| `saved-namespaces` | dir -- | list the files there made by `save-namespace` |
| `saved-workspaces` | dir -- | list the files there made by `save-all` |

`include` adds to a namespace that exists already; erase it first to have only
what is in the file. A binary file belongs to one version of Forthright.

## 13. All the words

In the stack column, what a word takes is before `--` and what it leaves is
after. `seq` is a string or an array, `f` is true or false.

### Stack and arithmetic

| Word | Stack | Meaning |
|---|---|---|
| `dup` `drop` `swap` `over` `rot` | | as in Forth |
| `clear` | ... -- | empty the stack |
| `+` `-` `*` `/` `mod` | a b -- c | |
| `negate` `abs` `sqrt` `exp` `ln` | a -- b | |
| `sin` `cos` `tan` `atan` | a -- b | in radians |
| `pow` | a b -- c | a to the power b |
| `min` `max` | a b -- c | |
| `int` `floor` `round` | a -- n | to an integer; `int` drops the fraction |
| `float` | a -- b | |
| `random` | n -- r | from 0 to n - 1 |
| `seed` | n -- | make `random` repeatable |

### Comparison and logic

| Word | Stack | Meaning |
|---|---|---|
| `=` `<>` `<` `>` `<=` `>=` | a b -- f | |
| `0=` | a -- f | true if a is false |
| `and` `or` `xor` `not` | | on the bits of integers |

`not` flips every bit, so use it only on true (-1) and false (0). `0=` works on
anything.

### Strings and arrays

| Word | Stack | Meaning |
|---|---|---|
| `len` | seq -- n | |
| `at` | seq i -- x | an element, or a byte as an integer |
| `slice` | seq from to -- seq | |
| `&` | a b -- c | join two strings or two arrays |
| `find` | seq x -- i | position, or `nil` |
| `put` | x array i -- | |
| `push` | x array -- | |
| `pop` | array -- x | |
| `array` | n x -- array | n copies of x |
| `copy` `reverse` `sort` | array -- array | a new array |
| `sort-by` | array word -- array | word: a b -- f |
| `range` | from to -- array | |
| `each` | array word -- | |
| `map` `filter` | array word -- array | |
| `reduce` | array start word -- x | |
| `sum` | array -- n | |
| `join` | array sep -- s | |
| `split` | s sep -- array | |
| `lines` `chars` | s -- array | |
| `replace` | s old new -- s | every occurrence |
| `starts?` `ends?` | s part -- f | |
| `trim` `upper` `lower` | s -- s | case of A to Z only |
| `pad-left` `pad-right` | s width -- s | add spaces |
| `str` | x -- s | any value as text |
| `num` | s -- n | a number, or `nil` |
| `fixed` | n digits -- s | with that many decimals |
| `chr` | n -- s | one byte |
| `type` | x -- s | name of its type |

### Input, output and files

| Word | Stack | Meaning |
|---|---|---|
| `.` | x -- | print, with a space |
| `print` | x -- | print, strings without quotes |
| `.s` | -- | show the stack |
| `cr` `space` | -- | |
| `emit` | n -- | print one byte |
| `read-line` | -- s | or `nil` |
| `read-file` | name -- s | |
| `write-file` `append-file` | s name -- | |
| `file-exists?` | name -- f | |
| `delete-file` | name -- | |
| `rename-file` | old new -- | an error if the new name is taken |
| `files` | dir -- | print what is in a directory; `"."` is the current one |
| `file-list` | dir -- array | the names; those of directories end in `/` |
| `file-info` | name -- array | `[ kind namespaces bytes ]` |
| `include` | name -- | run a source file |

### Control and definitions

| Word | Meaning |
|---|---|
| `if else then` | |
| `for name ... next` | start end -- |
| `begin ... until`, `begin ... again`, `begin ... while ... repeat` | |
| `exit` | leave the word |
| `: name ... ;` | define a word |
| `{ params \| locals -- results }` | |
| `-> name` | store in a local, global or deferred word |
| `x var name` | create a global |
| `defer name` | create a deferred word |
| `' name` | the word as a value |
| `namespace name` `public` | see section 12 |
| `\\ text` | a comment kept with the word being defined, or the last one defined |
| `help name` | show it |
| `immediate` `postpone` `literal` `parse-name` `evaluate` | see section 11 |

### Other

| Word | Stack | Meaning |
|---|---|---|
| `execute` | word -- | run it |
| `catch` | word -- error | or `nil` |
| `throw` | x -- | |
| `assert` | f message -- | raise the message if f is false |
| `clock` | -- x | processor seconds used |
| `time` | -- n | the time in seconds |
| `doc` | word -- s | the comment kept with it, or `nil` |
| `words` | -- | list the words that can be used here |
| `args` | -- array | arguments of the script |
| `bye` | -- | leave |
| `halt` | n -- | leave with exit status n |

`args`, `bye` and `halt` belong to the `forthright` program, not to the C library.

## 14. Limits

| | |
|---|---|
| stack | about 65,000 values |
| nested calls | about 65,000 |
| one string | 268 million bytes |
| one array | 268 million elements |
| results a word can declare | 255 |
