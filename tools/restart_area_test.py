"""Place of the restart reason record: the lines of the linker script that put it between the BSS
and the heap are linked with the host ld after a BSS of different sizes."""
import subprocess
import tempfile
from pathlib import Path

repo = Path(__file__).resolve().parents[1]
router = repo / 'ra305x_ap_adv/ra305x_router'
BLOCK = 0x4000
BSS_START = 0x80216028

fragments = []
for name in ('arch/mips/target.ld.tmp', 'target.ld'):
    text = (router / name).read_bytes().decode('latin1')
    begin = text.index('__bss_end = .;') + len('__bss_end = .;')
    fragments.append(text[begin:text.index('__heap1_end =')])
assert fragments[0] == fragments[1], 'target.ld out of step with arch/mips/target.ld.tmp'

with tempfile.TemporaryDirectory(prefix='restart-area-') as temp:
    temp = Path(temp)
    (temp / 'empty.c').write_text('')
    subprocess.run(['gcc', '-c', 'empty.c'], cwd=temp, check=True)

    def area(bss_end):
        (temp / 'test.ld').write_text(
            'SECTIONS {\n .bss 0x%x (NOLOAD) : { . = . + 0x%x; }\n __bss_end = .;\n%s\n'
            ' /DISCARD/ : { *(*) }\n}\n' % (BSS_START, bss_end - BSS_START, fragments[0]))
        subprocess.run(['ld', '-T', 'test.ld', '-o', 'test.elf', 'empty.o'], cwd=temp, check=True)
        out = subprocess.run(['nm', 'test.elf'], cwd=temp, capture_output=True, text=True, check=True).stdout
        symbols = {line.split()[-1]: int(line.split()[0], 16) & 0xffffffff for line in out.splitlines()}
        start = symbols['restart_reason_area']
        # after the BSS, on its own cache lines, and the heap right after it
        assert bss_end <= start < bss_end + BLOCK and start % 32 == 0, 'record over the BSS or too far from it'
        assert symbols['__heap1'] == start + 64, 'the heap does not start right after the record'
        return start

    # builds whose BSS ends in the same block share the address
    assert area(0x80275c24) == area(0x802779ec) == area(0x80278000) == 0x80278000, 'the record moved'
    # past the boundary it moves to the next one
    assert area(0x80278008) == area(0x8027bfff) == 0x8027c000

print('PASS restart reason area')
