#!/usr/bin/env python3
"""Tests of tools/minify_web.py: hard cases, and the real pages keep the same tokens and pass the page tests."""
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from minify_web import minify_css, minify_js

repo = pathlib.Path(__file__).resolve().parent.parent
tool = repo / 'tools/minify_web.py'
web = repo / 'ra305x_ap_adv/ra305x_router/websrc/web'


def js(source, expected):
    got = minify_js(source)
    assert got == expected, (source, got, expected)
    assert minify_js(got) == got, ('not idempotent', source)


def css(source, expected):
    got = minify_css(source)
    assert got == expected, (source, got, expected)
    assert minify_css(got) == got, ('not idempotent', source)


js('// head\n\n\tvar a = 1;  // one\r\n\n  /* block\n     more */\n  b();   \n', 'var a = 1;\nb();\n')
js('a = "http://x/y"; // c\nb = \'/* no */\';\n', 'a = "http://x/y";\nb = \'/* no */\';\n')
js('a = "say \\"//\\" now"; b = \'it\\\'s //\';\n', 'a = "say \\"//\\" now"; b = \'it\\\'s //\';\n')
# a string continued with a backslash keeps the spaces of the next line
js('s = "one \\\n    // two  \\\n  ";\n', 's = "one \\\n    // two  \\\n  ";\n')
# regular expressions: comment openers, quotes and slashes inside them
js('r = /\\/*x/g; // c\n', 'r = /\\/*x/g;\n')
js('r = /[/*]/.test(s); // c\n', 'r = /[/*]/.test(s);\n')
js('s.replace(/"/g, \'"\'); // c\n', 's.replace(/"/g, \'"\');\n')
js('return /\'/.test(s) // c\n', 'return /\'/.test(s)\n')
js('if (a) /"/.test(s); // c\n', 'if (a) /"/.test(s);\n')
js('f = function () {}\n/"/.test(s); // c\n', 'f = function () {}\n/"/.test(s);\n')
# divisions
js('x = a / b / c; // d\n', 'x = a / b / c;\n')
js('x = (a + 1) / 2 + v[0] / 3 + i++ / 4; // "\n', 'x = (a + 1) / 2 + v[0] / 3 + i++ / 4;\n')
js('x = 1. / 2 + o.in / 3; // "\n', 'x = 1. / 2 + o.in / 3;\n')
# a removed comment still separates the tokens, a multi-line one still ends the line
js('a+/* x */+b\n', 'a+ +b\n')
js('return/* a\n */1\n', 'return\n1\n')
js('a = b\n\n   (c)\n', 'a = b\n(c)\n')
for bad in ('a = "x\n";\n', '/* open\n', 'a = `x`;\n', 'a = /x\n', 'a <!-- b\n', 'a = 1; // \xe2\x80\xa8 b\n'):
    try:
        minify_js(bad)
    except ValueError:
        continue
    raise AssertionError(('accepted', bad))

css('/* head */\n\na {\n    color : red ;   /* c */\n}\n', 'a {\ncolor : red ;\n}\n')
css('a::after{content:"/* keep  */ //"}\n', 'a::after{content:"/* keep  */ //"}\n')
css('b{background:url(data:image/svg+xml,/*x*/)} /* c */\n', 'b{background:url(data:image/svg+xml,/*x*/)}\n')
css('b{background:url( "a b.png" )}\n', 'b{background:url( "a b.png" )}\n')
css('.a/**/.b{}\n', '.a/**/.b{}\n')
css('a{x:1;/* c */y:2}\n  .c\n  .d{}\n', 'a{x:1;y:2}\n.c\n.d{}\n')

with tempfile.TemporaryDirectory() as tmp:
    tmp = pathlib.Path(tmp)

    # the command: markers are left alone, a file that cannot be read stops it and nothing is written
    d = tmp / 'cmd'
    d.mkdir()
    (d / 'a.js').write_bytes(b'  a = "\xc3\xa8"; // c\n')
    (d / 'm.js').write_bytes(b'  /*OPT#X*/ b();\n/*END_OPT*/\n')
    (d / 'p.html').write_bytes(b'  <!-- c -->\n')
    subprocess.run([sys.executable, str(tool), str(d)], check=True, stdout=subprocess.DEVNULL)
    assert (d / 'a.js').read_bytes() == b'a = "\xc3\xa8";\n'
    assert (d / 'm.js').read_bytes() == b'  /*OPT#X*/ b();\n/*END_OPT*/\n'
    assert (d / 'p.html').read_bytes() == b'  <!-- c -->\n'
    (d / 'a.js').write_bytes(b'  a(); // c\n')
    (d / 'z.js').write_bytes(b'/* open\n')
    failed = subprocess.run([sys.executable, str(tool), str(d)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    assert failed.returncode != 0 and (d / 'a.js').read_bytes() == b'  a(); // c\n'

    # the real pages, on a copy
    small = tmp / 'web'
    shutil.copytree(web, small)
    subprocess.run([sys.executable, str(tool), str(small)], check=True, stdout=subprocess.DEVNULL)

    # same tokens and same line breaks between them, according to the JavaScript parser bundled with node
    check = tmp / 'tokens.js'
    check.write_text('''
const fs = require('fs'), acorn = require('internal/deps/acorn/acorn/dist/acorn');
function tokens(file) {
  const src = fs.readFileSync(file, 'utf8'), list = [];
  let end = 0;
  for (const t of acorn.tokenizer(src, {ecmaVersion: 5})) {
    list.push([t.type.label, src.slice(t.start, t.end), src.slice(end, t.start).indexOf('\\n') >= 0 && end > 0]);
    end = t.end;
  }
  return JSON.stringify(list);
}
if (tokens(process.argv[2]) !== tokens(process.argv[3])) { console.error('tokens differ: ' + process.argv[2]); process.exit(1); }
''')
    scripts = sorted(web.glob('*.js'))
    assert scripts
    for f in scripts:
        subprocess.run(['node', '--expose-internals', str(check), str(f), str(small / f.name)], check=True)
        assert (small / f.name).stat().st_size < f.stat().st_size, f.name

    # the page tests with the reduced scripts executed in place of the originals. Their assertions on the source text
    # keep reading the originals (they depend on indentation), so the replacement happens where the code is run.
    preload = tmp / 'reduced.js'
    preload.write_text('''
const fs = require('fs'), path = require('path'), vm = require('vm');
const read = (dir, n) => fs.readFileSync(path.join(dir, n), 'utf8');
const reduced = new Map(), used = new Set();
for (const n of fs.readdirSync(process.env.WEB_ORIG).filter(n => n.endsWith('.js')))
  reduced.set(read(process.env.WEB_ORIG, n), [n, read(process.env.WEB_SMALL, n)]);
for (const fn of ['runInContext', 'runInNewContext', 'runInThisContext']) {
  const run = vm[fn];
  vm[fn] = function (code, ...rest) {
    const hit = reduced.get(code);
    if (hit) { used.add(hit[0]); code = hit[1]; }
    return run.call(this, code, ...rest);
  };
}
process.on('exit', () => fs.appendFileSync(process.env.WEB_USED, [...used].join('\\n') + '\\n'));
''')
    used = tmp / 'used.txt'
    env = dict(os.environ, WEB_ORIG=str(web), WEB_SMALL=str(small), WEB_USED=str(used))
    for name in ('wifi_ui_test.js', 'firewall_ui_test.js'):
        subprocess.run(['node', '-r', str(preload), str(repo / 'tools' / name), str(web / 'index.html')], check=True,
                       env=env, stdout=subprocess.DEVNULL)
    assert {f.name for f in scripts} <= set(used.read_text().split()), 'every script ran reduced'

    # the style sheets differ from the originals only in comments and whitespace
    for f in web.glob('*.css'):
        words = lambda p: re.sub(r'/\*.*?\*/', ' ', p.read_text(encoding='utf-8'), flags=re.S).split()
        assert words(f) == words(small / f.name), f.name

# the build runs the tool on its copy of the pages, after dos2unix
for p in ('webpages/Makefile', 'websrc/scripts/Makefile'):
    mk = (repo / 'ra305x_ap_adv/ra305x_router' / p).read_text()
    assert '\tpython3 $(MINIFY) $(WEB_DIR)\n' in mk and mk.index('$(DOS2UNIX) *.*') < mk.index('python3 $(MINIFY)'), p
    assert '\nMINIFY\t= $(TOPDIR)/../../tools/minify_web.py\n' in mk, p
print('PASS minify_web')
