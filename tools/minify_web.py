#!/usr/bin/env python3
"""Removes comments, indentation, trailing spaces and empty lines from the .js and .css web pages.

Usage: minify_web.py <directory>    (rewrites the files in place: run it on the build copy, never on websrc)

Line breaks between statements are kept (automatic semicolon insertion) and no name is changed.
String and regular expression literals are copied byte for byte. Anything that cannot be read with
certainty is an error: no file is written and the build stops.
"""
import os
import re
import sys

# markers of the page compiler (webcomp_sin.c): a file that uses them is left as it is
MARKERS = (b'<%', b'DO_CGI', b'/*REAL', b'REAL*/', b'/*DEMO*/', b'/*END_DEMO*/', b'/*OPT', b'/*END_OPT*/')

SPACE = ' \t\r\f\v'
# after these words a '/' starts a regular expression
REGEX_WORDS = frozenset('return typeof delete void in instanceof new throw case do else'.split())
# after the ')' that closes the head of these statements too
HEAD_WORDS = frozenset(('if', 'while', 'for', 'with'))

NUMBER = re.compile(r'0[xX][0-9a-fA-F]+|(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?')
WORD = re.compile(r'[A-Za-z0-9_$\x80-\xff]+')
JS_STRING = {q: re.compile(r'%s(?:\\\r\n|\\[\s\S]|[^\\\r\n%s])*%s' % (q, q, q)) for q in '"\''}
JS_REGEX = re.compile(r'/(?:\\.|\[(?:\\.|[^\]\\\r\n])*\]|[^/\\\[\r\n])+/[A-Za-z]*')
CSS_URL = re.compile(r'url\([ \t\r\n]*(?![ \t\r\n"\'])(?:\\.|[^)\\\r\n])*\)', re.I)


class Output:
    """Collects the text: whitespace is written only between two pieces of the same line."""

    def __init__(self):
        self.parts = []
        self.pending = ''
        self.line_start = True

    def emit(self, text):
        if not self.line_start:
            self.parts.append(self.pending)
        self.parts.append(text)
        self.pending = ''
        self.line_start = False

    def newline(self):
        if not self.line_start:
            self.parts.append('\n')
        self.pending = ''
        self.line_start = True

    def text(self):
        return ''.join(self.parts)


def fail(text, pos, what):
    raise ValueError('line %d: %s' % (text.count('\n', 0, pos) + 1, what))


def comment_end(text, pos):
    end = text.find('*/', pos + 2)
    if end < 0:
        fail(text, pos, 'unterminated comment')
    return end + 2


def minify_js(text):
    # U+2028/U+2029 (UTF-8 bytes read as latin-1) end a line in JavaScript
    for sep in ('\xe2\x80\xa8', '\xe2\x80\xa9'):
        if sep in text:
            fail(text, text.index(sep), 'raw line separator character')
    out = Output()
    regex_ok = True     # a '/' here starts a regular expression, not a division
    last = ''           # previous token
    parens = []         # for each open '(': does it belong to if/while/for/with
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == '\n':
            out.newline()
            i += 1
        elif c in SPACE:
            out.pending += c
            i += 1
        elif text.startswith('//', i):
            end = text.find('\n', i)
            i = n if end < 0 else end
        elif text.startswith('/*', i):
            end = comment_end(text, i)
            if '\n' in text[i:end]:
                out.newline()
            elif not out.pending:
                out.pending = ' '
            i = end
        elif c in '"\'':
            m = JS_STRING[c].match(text, i)
            if not m:
                fail(text, i, 'unterminated string')
            out.emit(m.group())
            regex_ok, last, i = False, c, m.end()
        elif c == '/' and regex_ok:
            m = JS_REGEX.match(text, i)
            if not m:
                fail(text, i, 'unterminated regular expression')
            out.emit(m.group())
            regex_ok, last, i = False, '/re/', m.end()
        elif c == '`' or text.startswith('<!--', i):
            fail(text, i, 'construct not supported')
        else:
            m = NUMBER.match(text, i) if c in '.0123456789' else None
            if m:
                tok, regex_ok = m.group(), False
            else:
                m = WORD.match(text, i)
                if m:
                    tok = m.group()
                    # "x.return / 2" is a property, not the keyword
                    regex_ok = tok in REGEX_WORDS and last != '.'
                else:
                    tok = text[i:i + 2] if text[i:i + 2] in ('++', '--') else c
                    regex_ok = tok not in (')', ']', '++', '--')
                    if tok == '(':
                        parens.append(last in HEAD_WORDS)
                    elif tok == ')':
                        regex_ok = parens.pop() if parens else False
            out.emit(tok)
            last = tok
            i += len(tok)
    out.newline()
    return out.text()


def minify_css(text):
    out = Output()
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == '\n':
            out.newline()
            i += 1
        elif c in SPACE:
            out.pending += c
            i += 1
        elif text.startswith('/*', i):
            end = comment_end(text, i)
            before = '' if out.line_start or out.pending else out.parts[-1][-1]
            after = text[end:end + 1]
            # a comment is not whitespace in CSS: between two words it stays
            if before in ('', '{', '}', ';', ',') or after in ('', '{', '}', ';', ',', '\n') or after in SPACE:
                if '\n' in text[i:end]:
                    out.newline()
            else:
                out.emit(text[i:end])
            i = end
        elif c in '"\'':
            m = JS_STRING[c].match(text, i)
            if not m:
                fail(text, i, 'unterminated string')
            out.emit(m.group())
            i = m.end()
        elif c == '\\':
            out.emit(text[i:i + 2])
            i += 2
        else:
            m = CSS_URL.match(text, i) if c in 'uU' else None
            tok = m.group() if m else c
            out.emit(tok)
            i += len(tok)
    out.newline()
    return out.text()


MINIFIERS = {'.js': minify_js, '.css': minify_css}


def main(argv):
    if len(argv) != 2 or not os.path.isdir(argv[1]):
        sys.stderr.write('usage: minify_web.py <directory>\n')
        return 2
    done = []
    for root, dirs, files in os.walk(argv[1]):
        dirs.sort()
        for name in sorted(files):
            minify = MINIFIERS.get(os.path.splitext(name)[1].lower())
            if not minify:
                continue
            path = os.path.join(root, name)
            with open(path, 'rb') as f:
                data = f.read()
            if any(m in data for m in MARKERS):
                print('minify: %s has page compiler markers, left as it is' % name)
                continue
            try:
                # latin-1 maps every byte to one character: UTF-8 text passes unchanged
                small = minify(data.decode('latin-1')).encode('latin-1')
            except ValueError as e:
                sys.stderr.write('ERROR: minify: %s: %s\n' % (path, e))
                return 1
            done.append((path, name, len(data), small))
    for path, name, size, small in done:
        with open(path, 'wb') as f:
            f.write(small)
        print('minify: %s %d -> %d bytes' % (name, size, len(small)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
