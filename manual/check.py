#!/usr/bin/env python3
"""Check the manual against the program.  Usage: check.py [path of forthright]

  * Each "source" block is run by itself.  Whatever follows "=> " in a comment is
    what the block should print; differences in spacing are ignored.
  * Each "session" block is typed at the prompt and must match exactly.
  * The programs in examples/ must print what is in their .out files.
  * Every built-in word and syntax word must have an entry in the reference, and
    every entry must be a word."""
import glob, os, re, subprocess, sys, tempfile

here = os.path.dirname(os.path.abspath(__file__))
exe = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else here + '/../forthright')
counts = {'code blocks': 0, 'sessions': 0, 'programs': 0, 'words': 0}
failures = 0


def run(args, text, cwd):
    p = subprocess.run([exe] + args, input=text.encode(), stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, timeout=10, cwd=cwd)
    return p.stdout.decode(errors='replace')


def compare(kind, where, want, got):
    global failures
    counts[kind] += 1
    if want != got:
        failures += 1
        print('FAIL: %s\n  want: %r\n  got:  %r' % (where, want, got))


def blocks(name):
    for path in sorted(glob.glob(here + '/chapters/*.tex')):
        text = open(path, encoding='utf-8').read()
        for m in re.finditer(r'\\begin\{%s\}\n(.*?)\\end\{%s\}' % (name, name), text, re.S):
            line = text.count('\n', 0, m.start()) + 1
            yield '%s:%d' % (os.path.basename(path), line), m.group(1)


for where, body in blocks('source'):
    want = ' '.join(m for m in re.findall(r'(?m)(?:^|\s)\\ .*?=> (.*)$', body))
    with tempfile.TemporaryDirectory() as d:
        got = run(['-'], body, d)
    compare('code blocks', where, ' '.join(want.split()), ' '.join(got.split()))

for where, body in blocks('session'):
    typed, want = '', ''
    for line in body.splitlines():
        m = re.match(r'([^\s<>]*> |\.\.\. )(.*)', line)
        if m:
            typed += m.group(2) + '\n'
            want += m.group(1)
        else:
            want += line + '\n'
    with tempfile.TemporaryDirectory() as d:
        got = run([], typed, d)
    got = re.sub(r'[^\s<>]*> \n$', '', got)     # the prompt after the last line
    tidy = lambda s: re.sub(r' +(?=\n)', '', s)
    compare('sessions', where, tidy(want), tidy(got))

for out in sorted(glob.glob(here + '/examples/*.out')):
    base = out[:-4]
    if not os.path.exists(base + '.fr'):
        continue                                # the C example: see the Makefile
    read = lambda ext: open(base + ext).read() if os.path.exists(base + ext) else ''
    got = run([os.path.basename(base) + '.fr'] + read('.args').split(), read('.in'),
              here + '/examples')
    compare('programs', os.path.basename(base) + '.fr', open(out).read(), got)

syntax = re.findall(r'\{ "([^"]+)", c_\w+ \}', open(here + '/../src/compile.c').read())
known = set(run(['-'], 'words\n', here).split()) | set(syntax) | {':', '\\\\'}
entries = set()
for path in glob.glob(here + '/chapters/*.tex'):
    entries |= set(re.findall(r'(?m)^% word: (\S+)$', open(path, encoding='utf-8').read()))
counts['words'] = len(entries)
for w in sorted(known - entries):
    failures += 1
    print('FAIL: no entry for the word', w)
for w in sorted(entries - known):
    failures += 1
    print('FAIL: entry for something that is not a word:', w)

print('manual: checked ' + ', '.join('%d %s' % (n, k) for k, n in counts.items())
      + '; %d failed' % failures)
sys.exit(failures != 0)
