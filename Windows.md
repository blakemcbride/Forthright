# Forthright on Windows

There are four ways to get a Windows version. All have every feature, and saved
workspaces can be exchanged with other systems.

| Way | Makes | Tested |
|---|---|---|
| Built on Linux with `zig` | a normal Windows program | yes, 64 and 32 bits, all tests under Wine |
| MSYS2 with MinGW-w64 | a normal Windows program | not yet |
| Microsoft's compiler | a normal Windows program | not yet |
| Cygwin | a program that needs Cygwin's DLL | not yet |

## On Linux, with zig

```sh
make windows            # makes build/windows/forthright.exe
make windows-test       # runs the tests on it; needs Wine
```

The program is a single file that can be copied to a Windows machine. For 32 bits:

```sh
make windows W=build/windows32 WINCC="zig cc -target x86-windows-gnu"
```

## MSYS2

In the "UCRT64" shell, with the packages `make` and `mingw-w64-ucrt-x86_64-gcc`:

```sh
make
make test
```

## Microsoft's compiler

In a "Developer Command Prompt" of Visual Studio 2019 (16.8) or later:

```bat
nmake /f Makefile.msvc
nmake /f Makefile.msvc test
```

## Cygwin

With the packages `make` and `gcc-core`, use `make` and `make test`. Cygwin
provides POSIX, so this uses the same code as Linux.

## What to know

- In file names, both `/` and `\` work. In a string, a backslash is written
  twice, so `/` is easier: `"C:/work" files`.
- File names may contain any characters from Windows 10 version 1903 on. This
  comes from the resource in `windows/`, which plain `make` in MSYS2 leaves out;
  there, names outside the system's own character set do not work.
- Text printed to a file or another program has Windows line ends. Files written
  with `write-file` have exactly the bytes given.
- `rename-file` cannot change only the case of a name, because Windows takes the
  two names to be the same file.
