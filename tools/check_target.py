"""Compile tools/check_target.c with the flags ninja uses for src/siw917_wifi_config.c.

A compile-time check that a build directory really has the SDK target its
board needs (chip, flash mode, 32 kHz clocks, RF switch bits). Nothing is
linked or run.

usage: python tools/check_target.py <build_dir> <arm-none-eabi-gcc> <-Dflag>...

  Gemini QFN:  -DEXPECT_FE=BIT(30) -DEXPECT_SC=0       -DEXPECT_QFN
  Gemini B0:   -DEXPECT_FE=BIT(30) -DEXPECT_SC=BIT(23) -DEXPECT_GEMINI
  Wio/Veda:    -DEXPECT_FE=BIT(30) -DEXPECT_SC=BIT(23) -DEXPECT_GEMINI -DEXPECT_WIO
  dev kit:     -DEXPECT_FE=BIT(30) -DEXPECT_SC=BIT(23)
"""
import glob
import os
import re
import subprocess
import sys
import tempfile

build, gcc = sys.argv[1:3]
extra = sys.argv[3:]
tree = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
check = os.path.join(tree, 'tools', 'check_target.c')
text = ''.join(open(f, encoding='utf-8').read()
               for f in glob.glob(build + '/**/*.ninja', recursive=True))
m = re.search(r'^build [^\n]*siw917_wifi_config\.c\.obj:[^\n]*\n((?:  [^\n]*\n)+)', text, re.M)
if not m:
    sys.exit('build statement for siw917_wifi_config.c not found in ' + build)
v = dict(re.findall(r'^  (\w+) = (.*)$', m.group(1), re.M))
args = ' '.join([v.get('DEFINES', ''), v.get('INCLUDES', ''), v.get('FLAGS', '')])
args = args.replace('$$', '\0').replace('$:', ':').replace('\0', '$')
args += ' -I"%s/src" -fsyntax-only ' % tree + ' '.join('"%s"' % e for e in extra)
# A response file: the command line is longer than cmd.exe allows.
fd, rsp = tempfile.mkstemp(suffix='.rsp')
with os.fdopen(fd, 'w') as f:
    f.write(args.replace('\\', '/'))
r = subprocess.run([gcc, '@' + rsp, check], cwd=build, capture_output=True, text=True)
os.remove(rsp)
print(('PASS ' if r.returncode == 0 else 'FAIL ') + os.path.basename(os.path.normpath(build))
      + ' ' + ' '.join(extra))
if r.returncode:
    print('\n'.join(l for l in r.stderr.splitlines() if 'error' in l)[:600])
sys.exit(r.returncode)
