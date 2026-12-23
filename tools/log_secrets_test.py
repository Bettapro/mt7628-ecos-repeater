#!/usr/bin/env python3
"""No log statement of the Wi-Fi driver may print a key, a passphrase, a PIN or a PMKID."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / 'ra305x_drivers/Jedi_7628'
FILES = """embedded/ap/ap_apcli.c embedded/ap/ap_assoc.c embedded/ap/ap_cfg.c embedded/ap/ap_wds.c
embedded/ap/ap_wpa.c embedded/ap/apcli_ctrl.c embedded/common/cmm_cfg.c embedded/common/cmm_info.c
embedded/common/cmm_profile.c embedded/common/cmm_tkip.c embedded/common/cmm_wep.c
embedded/common/cmm_wpa.c embedded/mcu/andes_mt.c hw_ctrl/cmm_asic_mt.c""".split()

CALL = re.compile(r'\b(?:MTWF_LOG|DBGPRINT\w*|printk|printf|diag_printf|hex_dump)\s*\(')
TOKEN = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|/\*.*?\*/|//[^\n]*', re.S)
# a secret label in the format text, followed by a conversion
LABEL = re.compile(r'(?:\bkey\d?|_key|keystr|keyvalue|psk|pmk|pmkid|(?<!digit)pincode|pin code|\bpin)'
                   r'(?:\(seq-%d\))?(?:\s*[=:(]\s*|\\t+)%', re.I)
# a secret passed as an argument, whatever the text says
VALUE = re.compile(r'(?:->|\.)(?:PSK|PMK|radius_key|KeyMaterial|Key)\b\s*(?=[\[,)])'
                   r'|\b(?:keyString|WscEnrolleePinCode|WscPinCode)\b\s*(?=[,)])|\bdigest\s*\[')
DUMP = re.compile(r'hex_dump\s*\(\s*"[^"]*(?:PMK|PTK|GTK|KEY|PSK|N9: Cmd)', re.I)
# answers of an "iwpriv show" command, asked for on purpose
ALLOWED = ('"WscInfo:\\n"',)


def code(text):
    """the source without comments and "#if 0" blocks, with the same line numbers"""
    text = TOKEN.sub(lambda m: m.group(0) if m.group(0)[0] in '"\'' else '\n' * m.group(0).count('\n'), text)
    lines = text.split('\n')
    skip = 0
    for n, line in enumerate(lines):
        word = line.strip()
        if skip:
            if re.match(r'#\s*if', word):
                skip += 1
            elif re.match(r'#\s*endif', word) or (skip == 1 and re.match(r'#\s*el', word)):
                skip -= 1
            lines[n] = ''
        elif re.match(r'#\s*if\s+0\b', word):
            skip = 1
            lines[n] = ''
    return '\n'.join(lines)


def statements(text):
    for match in CALL.finditer(text):
        depth, end, quote = 1, match.end(), ''
        while end < len(text) and depth:
            char = text[end]
            if quote:
                if char == '\\':
                    end += 1
                elif char == quote:
                    quote = ''
            elif char in '"\'':
                quote = char
            elif char in '()':
                depth += 1 if char == '(' else -1
            end += 1
        yield text.count('\n', 0, match.start()) + 1, text[match.start():end]


def main():
    bad = []
    for name in FILES:
        for line, statement in statements(code((ROOT / name).read_text(encoding='latin-1'))):
            if any(mark in statement for mark in ALLOWED):
                continue
            strings = r'"((?:\\.|[^"\\])*)"'
            fmt = ''.join(re.findall(strings, statement))
            # the length of a secret may be printed
            args = re.sub(r'strlen\([^()]*\)', '0', re.sub(strings, '""', statement))
            if LABEL.search(fmt) or VALUE.search(args) or DUMP.search(statement):
                bad.append('%s:%d: %s' % (name, line, ' '.join(statement.split())[:120]))
    if bad:
        print('\n'.join(bad))
        print('FAIL: %d log statement(s) print a secret' % len(bad))
        sys.exit(1)
    print('PASS: no log statement prints a secret')


if __name__ == '__main__':
    main()
