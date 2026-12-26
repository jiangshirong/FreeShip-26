"""Opt-in production OpenFOAM component install in a disposable directory."""
from pathlib import Path
import argparse
import json
import os
import subprocess
import tempfile
from private_desktop import require_private_desktop

root = Path(__file__).resolve().parent
parser = argparse.ArgumentParser()
parser.add_argument('--output', required=True, type=Path)
out = parser.parse_args().output.resolve()
out.mkdir()
report = {'status':'error', 'cases':[]}
try:
    if os.name == 'nt':
        report['desktop'] = require_private_desktop()
    qt = Path(os.environ['FREESHIP_COMPONENT_QT'])
    env = dict(os.environ, PATH=str(qt/'bin')+os.pathsep+os.environ['PATH'],
               QT_PLUGIN_PATH=str(qt/'plugins'), TEMP=str(out), TMP=str(out))
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        if os.name == 'nt':
            # Compress only this disposable staging area, never the installed runtime.
            subprocess.run(['compact.exe','/C','/Q',tmp],check=True)
        exe = Path(tmp)/('probe.exe' if os.name=='nt' else 'probe')
        cmd = [os.getenv('CXX','g++'), '-std=c++17','-I'+str(root.parent/'FreeShip-Qt/src'),
               *['-I'+str(qt/'include'/s) for s in ('','QtCore','QtNetwork')],
               str(root/'qt/openfoam_component_probe.cpp'), '-L'+str(qt/'lib'), '-lQt6Network','-lQt6Core','-o',str(exe)]
        subprocess.run(cmd,cwd=tmp,env=env,check=True)
        result = subprocess.run([exe],cwd=tmp,env=env,capture_output=True,timeout=600)
        report['status'] = 'pass' if result.returncode == 0 else 'fail'
        report['stderr'] = result.stderr.decode('utf-8','replace')[:600]
        report['exit_code'] = result.returncode
        for case in ('digest','cancel','install','solver','reuse'):
            report['cases'].append({'id':case,'status':'pass' if case+' pass' in result.stdout.decode() else 'not_run'})
except Exception as exc:
    report['error'] = str(exc)
(out/'report.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf8')
raise SystemExit(0 if report['status']=='pass' else 1)
