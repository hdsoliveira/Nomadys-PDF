"""The comment box: what is typed stays, and a removed comment comes back with u.

usage: comment.py [WORKDIR]      (BIN=path to use another binary)
"""
import os, shutil, subprocess, sys

repo = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
work = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else '/tmp/nomadys-comment')
binary = os.environ.get('BIN', f'{repo}/npdf')
failed = 0
NEW = 'vjjj0veeec'        # a highlight over three words, with a comment (the text cursor)
EDIT = 'c'                # on it again


def check(name, script, has, lacks=()):
    """Runs the script, saves, and reads the comments back with --export."""
    global failed
    d = f'{work}/{name}'
    shutil.rmtree(d, ignore_errors=True)
    for sub in ('cfg/nomadys-pdf', 'home', 'data', 'cache', 'run'):
        os.makedirs(f'{d}/{sub}')
    os.chmod(f'{d}/run', 0o700)
    open(f'{d}/cfg/nomadys-pdf/config', 'w').write(f'pdf_dirs = {d}\nautosave = false\n')
    pdf = f'{d}/in.pdf'
    shutil.copy(f'{repo}/tests/sample.pdf', pdf)
    env = dict(os.environ, HOME=f'{d}/home', XDG_DATA_HOME=f'{d}/data', XDG_CONFIG_HOME=f'{d}/cfg',
               XDG_CACHE_HOME=f'{d}/cache', XDG_RUNTIME_DIR=f'{d}/run', SDL_VIDEODRIVER='offscreen',
               SDL_RENDER_DRIVER='software')
    p = subprocess.run([binary, '--test-out', d, '--test-script', script + ':w<Enter><wait:300>:q!<Enter>', pdf],
                       env=env, capture_output=True, timeout=120)
    out = subprocess.run([binary, '--export', pdf], env=env, capture_output=True, text=True, timeout=60).stdout
    ok = p.returncode == 0 and all(s in out for s in has) and not any(s in out for s in lacks)
    print('ok  ' if ok else 'FAIL', name)
    if not ok:
        print(out, p.stderr.decode(errors='replace')[-1000:])
    failed |= not ok


check('esc-new', NEW + 'keep me<Esc>', ['keep me'])
check('esc-edit', NEW + 'first<Enter>' + EDIT + ' more<Esc>', ['first more'])
check('esc-emptied', NEW + 'first<Enter>' + EDIT + '<C-u><Esc>', ['first'])
check('removed', NEW + 'gone<Enter>' + EDIT + '<C-u><Enter>', [], ['gone'])
check('removed-undone', NEW + 'back<Enter>' + EDIT + '<C-u><Enter>u', ['back'])
check('removed-redone', NEW + 'gone<Enter>' + EDIT + '<C-u><Enter>u<C-r>', [], ['gone'])
sys.exit(failed)
