"""Nothing typed is lost to another program or a failed save; a deleted note leaves the file; TeX stays shut in.

usage: fixes.py [WORKDIR]      (BIN=path to use another binary; needs pdflatex for the equation cases)
"""
import os, shutil, subprocess, sys, time, zlib, re

repo = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
work = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else '/tmp/nomadys-fixes')
binary = os.environ.get('BIN', f'{repo}/npdf')
failed = 0
NEW = 'vjjj0veeec'


def check(what, ok):
    global failed
    print('ok  ' if ok else 'FAIL', what)
    failed |= not ok


def setup(name, config=''):
    d = f'{work}/{name}'
    if os.path.exists(f'{d}/doc'):
        os.chmod(f'{d}/doc', 0o700)
    shutil.rmtree(d, ignore_errors=True)
    for sub in ('cfg/nomadys-pdf', 'home', 'data', 'cache', 'run', 'doc'):
        os.makedirs(f'{d}/{sub}')
    os.chmod(f'{d}/run', 0o700)
    open(f'{d}/cfg/nomadys-pdf/config', 'w').write(f'pdf_dirs = {d}/doc\n' + config)
    shutil.copy(f'{repo}/tests/sample.pdf', f'{d}/doc/in.pdf')
    env = dict(os.environ, HOME=f'{d}/home', XDG_DATA_HOME=f'{d}/data', XDG_CONFIG_HOME=f'{d}/cfg',
               XDG_CACHE_HOME=f'{d}/cache', XDG_RUNTIME_DIR=f'{d}/run', SDL_VIDEODRIVER='offscreen',
               SDL_RENDER_DRIVER='software', NPDF_MESSAGES=f'{d}/messages')
    return d, env


def start(d, env, script):
    return subprocess.Popen([binary, '--test-out', d, '--test-script', script, f'{d}/doc/in.pdf'], env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def notes(env, pdf):
    return subprocess.run([binary, '--export', pdf], env=env, capture_output=True, text=True, timeout=30).stdout


def other_program(d):
    """Another program writes the file: the sample again, with a byte more."""
    shutil.copy(f'{repo}/tests/sample.pdf', f'{d}/doc/new')
    open(f'{d}/doc/new', 'ab').write(b'\n')
    os.replace(f'{d}/doc/new', f'{d}/doc/in.pdf')
    return open(f'{d}/doc/in.pdf', 'rb').read()


# an external change while there are unsaved notes, saved by hand or about to be autosaved
for name, config in (('external-manual', 'autosave = false\n'), ('external-autosave', 'autosave_delay_ms = 6000\n')):
    d, env = setup(name, config)
    # by hand: short waits, so the change is noticed; autosave: one long wait, so the save meets it first
    waits = '<wait:100>' * 60 if name == 'external-manual' else '<wait:6000>'
    p = start(d, env, NEW + 'keepme<Enter>' + waits + ':q!<Enter>')
    time.sleep(3)
    theirs = other_program(d)
    p.wait(timeout=60)
    conflict = f'{d}/doc/in.conflict.pdf'
    check(f'{name}: their file is left alone', open(f'{d}/doc/in.pdf', 'rb').read() == theirs)
    check(f'{name}: our note is in the copy', os.path.exists(conflict) and 'keepme' in notes(env, conflict))

# the folder cannot be written any more: :q refuses, :q! keeps a copy in the data folder
for name, quit_, config in (('readonly-q', ':q<Enter><wait:300>', 'autosave_delay_ms = 60000\n'),
                            ('readonly-force', ':q!<Enter>', 'autosave_delay_ms = 60000\n')):
    d, env = setup(name, config)
    p = start(d, env, NEW + 'keepme<Enter><wait:4000>' + quit_)
    time.sleep(2)
    os.chmod(f'{d}/doc', 0o500)
    p.wait(timeout=60)
    os.chmod(f'{d}/doc', 0o700)
    check(f'{name}: the note is in the data folder', 'keepme' in notes(env, f'{d}/data/nomadys-pdf/in.conflict.pdf'))
    if name == 'readonly-q':
        check('readonly-q: it said why', 'repeat to close' in open(f'{d}/messages').read())


# a deleted note that a popup or a reply still points at
def make_pdf(path, annots):
    objs = ['<</Type/Catalog/Pages 2 0 R>>', '<</Type/Pages/Kids[3 0 R]/Count 1>>',
            '<</Type/Page/Parent 2 0 R/MediaBox[0 0 612 792]/Annots[%s]>>' %
            ' '.join(f'{4 + i} 0 R' for i in range(len(annots)))] + annots
    out, offs = b'%PDF-1.7\n', []
    for i, o in enumerate(objs):
        offs.append(len(out))
        out += f'{i + 1} 0 obj\n{o}\nendobj\n'.encode()
    x = len(out)
    out += f'xref\n0 {len(objs) + 1}\n0000000000 65535 f \n'.encode()
    out += b''.join(f'{o:010d} 00000 n \n'.encode() for o in offs)
    open(path, 'wb').write(out + f'trailer\n<</Size {len(objs) + 1}/Root 1 0 R>>\nstartxref\n{x}\n%%EOF\n'.encode())


def everything(path):
    data = open(path, 'rb').read()
    for m in re.finditer(rb'stream\r?\n(.*?)endstream', data, re.S):
        try:
            data += zlib.decompressobj().decompress(m.group(1))
        except zlib.error:
            pass
    return data


def highlight(extra):
    return ('<</Type/Annot/Subtype/Highlight/Rect[100 690 300 710]/QuadPoints[100 710 300 710 100 690 300 690]'
            f'/NM(h1)/T(me)/Contents(SECRETNOTE){extra}>>')


for name, annots in (('popup', [highlight('/Popup 5 0 R'),
                                '<</Type/Annot/Subtype/Popup/Rect[320 600 500 700]/Parent 4 0 R>>']),
                     ('reply', [highlight(''), '<</Type/Annot/Subtype/Text/Rect[100 700 120 720]/IRT 4 0 R/NM(r1)'
                                               '/T(other)/Contents(answer)>>'])):
    d, env = setup(name, 'autosave = false\n')
    make_pdf(f'{d}/doc/in.pdf', annots)
    start(d, env, '<wait:300>\\l4x<Esc>:w copy.pdf<Enter><wait:300>:q!<Enter>').wait(timeout=60)
    copy = f'{d}/doc/copy.pdf'
    check(f'deleted note with a {name}: not in the copy',
          os.path.exists(copy) and b'SECRETNOTE' not in everything(copy))

# equations: still typeset, and TeX cannot read a file outside its folder
if shutil.which('pdflatex'):
    for name, tex in (('equation', '$x^2$'), ('tex-read', '$\\immediate\\pdfobj stream file{SECRET}'
                                              '\\pdfrefobj\\pdflastobj a$')):
        d, env = setup(name)
        open(f'{d}/home/key', 'w').write('TOPSECRETKEY\n')
        typed = tex.replace('SECRET', f'{d}/home/key').replace('<', '<lt>')
        start(d, env, NEW + typed + '<Enter><Esc><Esc>\\l4r<wait:6000><Esc><Esc>:q!<Enter>').wait(timeout=90)
        made = [f'{d}/cache/nomadys-pdf/math/{f}' for f in os.listdir(f'{d}/cache/nomadys-pdf/math')
                if f.endswith('.pdf')] if os.path.isdir(f'{d}/cache/nomadys-pdf/math') else []
        if name == 'equation':
            check('an equation is typeset', len(made) == 1)
        else:
            check('TeX cannot read the key', not any(b'TOPSECRETKEY' in everything(f) for f in made))
sys.exit(failed)
