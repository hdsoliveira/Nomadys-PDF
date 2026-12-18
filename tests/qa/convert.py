""":text, :images and :unlock: what they write, and that they replace nothing.

usage: convert.py [WORKDIR]      (BIN=path to use another binary; needs gs and pdftotext)
"""
import os, shutil, subprocess, sys

repo = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
work = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else '/tmp/nomadys-convert')
binary = os.environ.get('BIN', f'{repo}/npdf')
shutil.rmtree(work, ignore_errors=True)
for sub in ('cfg/nomadys-pdf', 'home', 'data', 'cache', 'run'):
    os.makedirs(f'{work}/{sub}')
os.chmod(f'{work}/run', 0o700)
open(f'{work}/cfg/nomadys-pdf/config', 'w').write(f'pdf_dirs = {work}\ncopy_dpi = 72\n')
env = dict(os.environ, HOME=f'{work}/home', XDG_DATA_HOME=f'{work}/data', XDG_CONFIG_HOME=f'{work}/cfg',
           XDG_CACHE_HOME=f'{work}/cache', XDG_RUNTIME_DIR=f'{work}/run', SDL_VIDEODRIVER='offscreen',
           SDL_RENDER_DRIVER='software')
failed = 0


def check(what, ok):
    global failed
    print('ok  ' if ok else 'FAIL', what)
    failed |= not ok


def run(script, pdf):
    p = subprocess.run([binary, '--test-out', work, '--test-script', script + '<wait:300>:q!<Enter>:q!<Enter>', pdf],
                       env=env, capture_output=True, timeout=120)
    check(f'runs {script}', p.returncode == 0)
    sys.stderr.write(p.stderr.decode(errors='replace')[-1500:] if p.returncode else '')


def read(name):
    return open(f'{work}/{name}', 'rb').read() if os.path.exists(f'{work}/{name}') else b''


shutil.copy(f'{repo}/tests/sample.pdf', f'{work}/in.pdf')
run(':text<Enter>:text 1 one.txt<Enter>:images 1<Enter>:images 1 jpg<Enter>:unlock<Enter>', f'{work}/in.pdf')
check('text written', len(read('in.txt').split()) > 3 and b'\r' not in read('in.txt'))
check('one page is part of all', read('one.txt') and read('one.txt').split()[0] == read('in.txt').split()[0])
check('png', read('in-p1.png').startswith(b'\x89PNG'))
check('jpg', read('in-p1.jpg').startswith(b'\xff\xd8'))
check('nothing to unlock', not read('in-unlocked.pdf'))

for name in ('in.txt', 'in-p1.png'):
    open(f'{work}/{name}', 'wb').write(b'mine')
run(':text<Enter>:images<Enter>', f'{work}/in.pdf')
check('nothing replaced', read('in.txt') == b'mine' and read('in-p1.png') == b'mine' and not read('in-p2.png'))

subprocess.run(['gs', '-q', '-sDEVICE=pdfwrite', '-sOwnerPassword=own', '-sUserPassword=pw', '-dEncryptionR=3',
                '-dKeyLength=128', '-o', f'{work}/enc.pdf', f'{repo}/tests/sample.pdf'], check=True)
before = read('enc.pdf')
run(f':e {work}/enc.pdf<Enter><wait:300>pw<Enter><wait:300>:unlock<Enter>', f'{work}/in.pdf')
out = subprocess.run(['pdftotext', f'{work}/enc-unlocked.pdf', '-'], capture_output=True)
check('unlocked copy opens with no password', out.returncode == 0 and out.stdout.strip())
check('no password data left', b'/Encrypt' not in read('enc-unlocked.pdf') and b'/Standard' not in read('enc-unlocked.pdf'))
check('original untouched', read('enc.pdf') == before)
# a big file: the second writing pass once read the file it was overwriting
open(f'{work}/big.ps', 'w').write('%!\n' + ''.join(
    f'/Helvetica findfont 12 scalefont setfont 72 700 moveto (Page {i}) show showpage\n' for i in range(400)))
subprocess.run(['gs', '-q', '-sDEVICE=pdfwrite', '-sOwnerPassword=own', '-dEncryptionR=3', '-dKeyLength=128',
                '-o', f'{work}/big.pdf', f'{work}/big.ps'], check=True)
run(':unlock<Enter>:text 1,3<Enter>:text 1- 5n.txt<Enter>', f'{work}/big.pdf')
out = subprocess.run(['pdftotext', f'{work}/big-unlocked.pdf', '-'], capture_output=True)
check('big unlocked copy is whole', out.returncode == 0 and not out.stderr and b'Page 399' in out.stdout)
check('a page list is not a file name', not read('1,3'))
check('a name starting with a number is not the end page', b'Page 399' in read('5n.txt'))

# the same pass runs on :w after a note was deleted
subprocess.run(['gs', '-q', '-sDEVICE=pdfwrite', '-o', f'{work}/w.pdf', f'{work}/big.ps'], check=True)
run('<C-v>vjjjjllllllC<wait:200>:w<Enter><wait:300>x<wait:200>:w<Enter><wait:500>', f'{work}/w.pdf')
out = subprocess.run(['pdftotext', f'{work}/w.pdf', '-'], capture_output=True)
check('saved after deleting a note: whole', not out.stderr and b'Page 399' in out.stdout)
sys.exit(failed)
