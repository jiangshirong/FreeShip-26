"""Immediate background checks and actual About version; isolated unified QA."""
import argparse,json,os,sys,subprocess,shutil,uuid
from datetime import datetime,timezone
from pathlib import Path
import qt_migration as q
import qt_editing as e
from qt_hydrostatics import verify_report_runtime
from private_desktop import require_private_desktop

p=argparse.ArgumentParser();p.add_argument('--output',type=Path,required=True)
p.add_argument('--reuse-build',type=Path);p.add_argument('--runtime',type=Path)
p.add_argument('--source-snapshot',action='store_true')
p.add_argument('--build-date-only',action='store_true')
a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);r=q.Report()
try:
    require_private_desktop()
    if a.reuse_build:
        from maintenance.build_pruning_candidate import build
        from maintenance.snapshot_ui_candidate import assemble
        catalogs=tuple(path.stem for path in (q.QT/'src/app/languages').glob('*.json'))
        compiled=build(out,a.reuse_build,extra_targets=('qt_update_about_tests',),
                       origin='Signed release notes and download progress',catalog_updates=catalogs)
        baseline=Path(os.environ['USERPROFILE'])/'AppData/Local/Programs/FreeShip26Qt'
        runtime=assemble(compiled,baseline,a.reuse_build/('update-startup-'+uuid.uuid4().hex[:8]),catalog_updates=catalogs)
        sys.path.insert(0,str(q.QT/'tools'))
        from build_updater import build as updater_build
        helper=out/'helper/FreeShipUpdater.exe'
        updater_build(helper,json.loads((q.QT/'tools/updates/channel.json').read_text('utf8')))
        shutil.copy2(helper,runtime/helper.name)
        shutil.copy2(compiled/'qt_update_about_tests.exe',runtime/'qt_update_about_tests.exe')
        path=runtime/'build-manifest.json';m=json.loads(path.read_text('utf8'))
        m['release_version']=json.loads((baseline/'build-manifest.json').read_text('utf8'))['release_version']
        m['created_utc']=datetime.fromtimestamp((runtime/'FreeShipQt.exe').stat().st_mtime,timezone.utc).isoformat()
        m['local_installation_role']='development; check-only updater; local work build, not a published release'
        for name in ('FreeShipUpdater.exe','qt_update_about_tests.exe'):
            m['binaries_sha256'][name]=q.common.digest_file(runtime/name)
        path.write_text(json.dumps(m,ensure_ascii=False,indent=2)+'\n','utf8')
    else:runtime=a.runtime.resolve()
    manifest=json.loads((runtime/'build-manifest.json').read_text('utf8'))
    if a.build_date_only:
        # This release check uses only the About probe, so unrelated historical
        # compiled test fingerprints may differ from the current test checkout.
        if not all(q.common.digest_file(runtime/name)==h for name,h in manifest['binaries_sha256'].items()):
            raise RuntimeError('Runtime files differ from the release-check manifest')
        expected=manifest['binaries_sha256'].get('qt_update_about_tests.exe')
        if not expected:
            raise RuntimeError('Release-check manifest is missing the About probe')
        q.run_child(r,'ui',runtime/'qt_update_about_tests.exe',[],out/'ui',platform='windows',timeout=60)
        image=out/'ui/version-information.png'
        if image.is_file():
            review=Path(out.anchor)/'FreeShip26Tests/review/release-build-date'/out.parent.name
            review.mkdir(parents=True,exist_ok=True)
            shutil.copy2(image,review/image.name)
            image=review/image.name
        r.data.update(created_utc=manifest['created_utc'], version=manifest['release_version'],
                      application_sha256=q.common.digest_file(runtime/'FreeShipQt.exe'))
        r.case('version-information-image', image.is_file(), evidence=str(image))
        e.write_report(r,out)
        raise SystemExit(int(bool(r.data['counts']['fail'] or r.data['counts']['error'])))
    r.data['runtime_verification']=verify_report_runtime(runtime,source_snapshot=a.source_snapshot)
    work_version=manifest['release_version']
    r.data.update(runtime=str(runtime),runtime_manifest_sha256=q.common.digest_file(runtime/'build-manifest.json'),application_sha256=q.common.digest_file(runtime/'FreeShipQt.exe'))
    if (runtime/'qt_update_about_tests.exe').exists():
        r.data['ui']=q.run_child(r,'ui',runtime/'qt_update_about_tests.exe',[],out/'ui',platform='windows',timeout=60)
        r.data['ui_en']=q.run_child(r,'ui-en',runtime/'qt_update_about_tests.exe',['--english'],out/'ui-en',platform='windows',timeout=60)
        r.data['ui_ja']=q.run_child(r,'ui-ja',runtime/'qt_update_about_tests.exe',['--japanese'],out/'ui-ja',platform='windows',timeout=60)
        from incremental_updates import exercise
        exercise(r,out/'loopback-progress',None,ui_runtime=runtime)
    request=out/'request.json';request.write_text(json.dumps({'history_file':str(out/'history.json'),'commands':[{'kind':'about_check'}]}),'utf8')
    r.data['production']=q.run_child(r,'production',runtime/'FreeShipQt.exe',['--verify-startup',request],out/'production',platform='windows',timeout=60)
    review=Path('D:/FreeShip26Tests/review/update-startup-20261117');review.mkdir(parents=True,exist_ok=True)
    if (out/'ui/version-information.png').exists():shutil.copy2(out/'ui/version-information.png',review/'version-information.png')
    if (out/'ui/about-update-available.png').exists():
        shutil.copy2(out/'ui/about-update-available.png',review/'about-update-release-notes.png')
    for language,folder in (('zh','ui'),('en','ui-en')):
        image=out/folder/'about-update-available.png'
        if image.exists():shutil.copy2(image,review/f'update-window-{language}.png')
    if (out/'loopback-progress/ui-live-download/window/live-download-progress.png').exists():
        shutil.copy2(out/'loopback-progress/ui-live-download/window/live-download-progress.png',review/'live-download-progress.png')
    for name in ('paused-download.png','resumed-after-restart.png'):
        image=out/'loopback-progress/ui-live-download/window'/name
        if image.exists():shutil.copy2(image,review/name)
    # Real production helper, real signed server response. No installer runs.
    for mode in ('--check','--download','--install'):
        result=out/(mode[2:]+'.json')
        done=subprocess.run([str(runtime/'FreeShipUpdater.exe'),mode,'--report',str(result)],creationflags=q.common.FLAGS,timeout=60)
        data=json.loads(result.read_text('utf-8-sig'));r.data[mode]=data
        if mode=='--check':r.case('signed-server-check-uses-work-version',done.returncode==0 and data.get('current_version')==work_version and data.get('status') in ('available','current'),observed=data)
        else:r.case('work-rejects-'+mode[2:],done.returncode!=0 and data.get('status')=='error' and data.get('network_bytes')==0,observed=data)
except Exception as ex:r.case('execution',status='error',reason=str(ex))
e.write_report(r,out);print(json.dumps({'counts':r.data['counts'],'report':str(out/'report.json')}))
raise SystemExit(int(bool(r.data['counts']['fail'] or r.data['counts']['error'])))
