# SPDX-License-Identifier: MIT
# link.py <vkd3d-proton build folder> <lab folder> <output folder>: the glue gets the compile line of d3d12core's main.c, malid3d12.dll its link line;
# only sources and names change.
import json, shlex, subprocess, sys
b, l, o = sys.argv[1:]


def ninja(*a):
    return subprocess.run(['ninja', '-C', b, '-t', *a], capture_output=True, text=True, check=True).stdout


text = ninja('compdb')
main = next(e for e in json.loads(text[text.index('['):]) if e['file'].endswith('libs/d3d12core/main.c'))
skip, c = False, []
for a in shlex.split(main['command']):
    if skip:
        skip = False
    elif a.endswith('d3d12core/main.c'):
        c.append(l + '/glue/glue.c')
    elif a in ('-o', '-MF', '-MQ', '/Fo', '/Fd'):
        skip = True
    elif not a.startswith(('/Fo', '/Fd', '-MD', '/showIncludes', '/clang:-MF', '/clang:-MQ', '/clang:-MD')):
        c.append(a)
c += ['-I' + b, '-I' + l + '/vkd3d-proton/libs/vkd3d', '/Fo' + o + '/obj/glue.obj']
subprocess.run(c, cwd=b, check=True)
print('glue ok')

line = [x for x in ninja('commands', 'libs/d3d12core/d3d12core.dll').splitlines() if 'd3d12core.dll' in x][-1]
open(o + '/link-d3d12core.txt', 'w').write(line + '\n')
k = []
for a in shlex.split(line):
    low = a.lower()
    if low.endswith(('main.c.obj', 'debug.c.obj', '.res', '.def')) or low.startswith(('/def:', '-def:', '/implib:', '-implib:', '/pdb:', '-pdb:')):
        continue
    if low.startswith(('/out:', '-out:', '/fe')):
        a = ('/Fe' if low.startswith('/fe') else '/OUT:') + o + '/malid3d12.dll'
    k.append(a)
at = next(i for i, a in enumerate(k) if a.lower().endswith(('.a', '.lib')))
k[at:at] = [o + '/obj/' + f + '.obj' for f in ('glue', 'callbacks', 'adapter', 'device', 'shader', 'list', 'surface')]
r = subprocess.run(k, cwd=b)
print('link', r.returncode)
sys.exit(r.returncode)
