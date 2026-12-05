"""Viewport camera/light: independent CPU/GPU math and real hidden UI callbacks.

No desktop control. Only private models/settings are used. Physical mouse, native
dialogs and multi-monitor appearance stay separate from these reproducible checks.
"""
import argparse
import json
import shutil
import time
from pathlib import Path
import qt_migration as q
import qt_editing as editing
from qt_locales import LANGUAGES
import fbm_preview_bytes


def read(path):return json.loads(Path(path).read_text('utf8'))


def visible_entries(entries):
    for entry in entries:
        if entry['visible']:
            yield entry
            yield from visible_entries(entry.get('children', []))

def corner_modes_match(item):
    modes=list(visible_entries(item.get('display_modes', [])))
    context=list(visible_entries(item.get('entries', [])))
    return (item.get('candidates')==1 and
            not any(entry.get('menu_role')=='render_mode' for entry in context) and
            all(entry.get('has_icon') for entry in modes) and
            {entry.get('view_operation') for entry in modes}==
            {'wireframe','fill','shade_1','shade_2','shade_3','inspect_faces'} and
            [entry['view_operation'] for entry in modes if entry['checked']]==
            ['fill' if item['filled'] else 'wireframe'])


def menu_signature(entries):
    fields = ('operation', 'object_name', 'document_operation', 'file_operation', 'view_operation',
              'menu_role', 'background_operation', 'focal_mm', 'shade_mode', 'coordinate_axis',
              'enabled', 'checkable', 'checked', 'shortcut')
    return [(tuple(e.get(key) for key in fields), menu_signature(e.get('children', [])))
            for e in entries if e['visible']]


def check_languages(r, observations, runtime):
    expected = {'zh'} | {catalog.stem for catalog in (runtime/'languages').glob('*.json')}
    r.case('menu.language-coverage', {e['id'] for e in observations} == expected)
    r.case('menu.no-localized-screenshot-checks', not any(
        'image' in view for e in observations if e['id'] != 'zh' for view in e.get('viewports', [])))

    def signature(language):
        return (menu_signature(language['toolbar']), {
            (view['projection'], view['filled']): menu_signature(view['entries'])
            for view in language['viewports'] if view['candidates'] == 1
        })

    default = next((e for e in observations if e['id'] == 'zh' and not e['error']), None)
    if default is None:
        r.case('menu.language-structure', status='not_run', reason='No usable default menu tree.')
        return
    reference = signature(default)
    for language in observations:
        prefix = 'menu.language-'+language['id']
        if language['error']:
            r.case(prefix, status='not_run', reason=language['error'])
            continue
        entries = list(visible_entries(language['toolbar']))
        for view in language['viewports']:
            entries.extend(visible_entries(view.get('entries', [])))
        actual = signature(language)
        r.case(prefix, bool(entries) and all(e['text'].strip() for e in entries) and
               len(actual[1]) == 8 and actual == reference)


def check_global_surface_controls(r, languages):
    # The user explicitly moved these shared actions to the top bar in 2026-11-23.
    toggles = {'show_normals', 'show_curvature'}
    shared = toggles | {'curvature_increase', 'curvature_decrease'}
    observed = {}
    for language in languages:
        view = next((b for b in language.get('toolbar', []) if b['object_name'] == 'StudioObserve'), {})
        global_entries = [e for e in visible_entries(view.get('children', [])) if e['operation'] in shared]
        popups = language.get('viewports', [])
        local = [e['operation'] for v in popups for e in visible_entries(v.get('entries', [])) if e['operation'] in shared]
        observed[language['id']] = dict(global_actions={e['operation']:e['checkable'] for e in global_entries},
                                        global_count=len(global_entries), local_actions=local,
                                        popup_count=sum(v['candidates']==1 for v in popups))
    expected = {key:key in toggles for key in shared}
    r.case('global-surface-controls-only-in-view-menu',
           set(observed)==set(LANGUAGES) and
           all(x['global_actions']==expected and x['global_count']==len(shared) and
               x['popup_count']==8 and not x['local_actions'] for x in observed.values()), observed=observed)


def check_toolbar_captions(r, languages, runtime):
    sources = {
        'StudioPoint': '点', 'StudioEdge': '边', 'StudioFace': '面',
        'StudioObserve': '视图', 'StudioModelCheck': '模型检查',
        'StudioTools': '工具', 'StudioCalculate': 'menu\x04计算',
    }
    english = read(runtime/'languages/en.json')['messages']
    r.case('toolbar.language-coverage', {entry['id'] for entry in languages} == set(LANGUAGES))
    for entry in languages:
        locale = entry['id']
        messages = read(runtime/f'languages/{locale}.json')['messages']
        expected = {name: messages.get(key) or english[key] for name, key in sources.items()}
        buttons = {button['object_name']: button for button in entry.get('toolbar', [])}
        captions = {name: (buttons.get(name, {}).get('button_text'), buttons.get(name, {}).get('menu_title'))
                    for name in sources}
        r.case(f'toolbar.live-menu-captions-{locale}', not entry['error'] and
               captions == {name: (text, text) for name, text in expected.items()},
               expected=expected, observed=captions)


def check_menu_parity(r, artifact, runtime):
    """Opt-in 2026-11-10 FreeShip_26 Qt menu decisions; the probe itself records only evidence."""
    evidence = read(artifact)
    toolbar = {entry['object_name']: entry for entry in evidence['toolbar']}
    root = list(visible_entries(evidence['entries']))
    r.case('menu.preferences-is-first', bool(root) and root[0]['operation'] == 'preferences')
    r.case('menu.file-keeps-recovery-without-idle-reconnect',
           any(e.get('file_operation') == 'recover' for e in root) and
           not any(e.get('file_operation') == 'resume_current' for e in root))
    r.case('menu.no-duplicate-file-or-history-entry', not any(
        e['operation'] == 'switch_language' or e['document_operation'] == 'project_settings' or
        e['text'].rstrip('….') in ('退出', '保存当前视图图片', '导出型线图 DXF', '撤销', '重做', '关于', '帮助')
        for e in root))
    r.case('menu.no-root-edit-view-help', not any(
        e['text'].startswith(('编辑', '视图', '帮助')) for e in evidence['entries'] if e['visible']))
    # Explicit 2026-11-13 shortcut simplification supersedes Qt standard aliases.
    r.case('menu.fit-undo-redo-shortcuts-registered', {'F', 'Ctrl+Z', 'Ctrl+Shift+Z'} <= set(evidence['window_shortcuts']))
    if not all(name in toolbar and 'children' in toolbar[name] for name in ('StudioObserve','StudioCalculate','StudioModelCheck','StudioEdge')):
        r.case('menu.toolbar-discovery', status='not_run', reason='See the toolbar tree in menu.json.')
        return
    view = list(visible_entries(toolbar['StudioObserve']['children']))
    r.case('menu.global-view-is-overlays-only',
           {'overlay_grid', 'hydro_display_menu', 'both_sides'} <= {e['operation'] for e in view} and
           not any('coordinate_axis' in e or e['operation'] == 'develop_plates' or
                   e['text'].rstrip('….') in ('船体填色', '型线图填色', '四视图', '收起属性面板', '适合窗口') for e in view))
    checks = list(visible_entries(toolbar['StudioModelCheck']['children']))
    r.case('menu.model-checks-colocated', {e['operation'] for e in checks} ==
           {'model_check', 'select_leaks', 'select_points_without_faces', 'select_negative_faces', 'repair_normals'})
    other_entries = [e for key, button in toolbar.items() if key != 'StudioModelCheck'
                     for e in visible_entries(button.get('children', []))]
    r.case('menu.no-other-check-routes', not any(e['operation'] in {
        'model_check','select_leaks','select_points_without_faces','select_negative_faces','repair_normals','develop_plates','delete','clear_selection'} for e in other_entries))
    edges = list(visible_entries(toolbar['StudioEdge']['children']))
    r.case('menu.single-split-command', [e['operation'] for e in edges if e['operation'].startswith('split_edge')] == ['split_edges'])
    view_layers=[e for e in visible_entries(toolbar['StudioObserve']['children']) if e['operation']=='layer_properties']
    r.case('menu.layer-management-in-dialog', 'StudioLayers' not in toolbar and len(view_layers)==1)
    calculations = toolbar['StudioCalculate']['children']
    methods = [e for group in calculations for e in visible_entries(group.get('children', []))
               if e['operation'].startswith('performance_')]
    r.case('menu.professional-calculations-remain-grouped', len(methods) == len({e['operation'] for e in methods}) == 19)

    observations = evidence.get('languages', [])
    check_languages(r, observations, runtime)
    check_global_surface_controls(r, observations)
    viewports = next((e.get('viewports', []) for e in observations if e['id'] == 'zh'), [])
    r.case('menu.four-view-two-mode-coverage', {(e['projection'], e['filled']) for e in viewports} ==
           {(projection, filled) for projection in range(4) for filled in (False, True)})
    for item in viewports:
        prefix = f"menu.view-{item['projection']}.{'filled' if item['filled'] else 'wire'}"
        if item['candidates'] != 1:
            r.case(prefix+'.discovery', status='not_run', reason='Context menu missing or ambiguous; see menu.json.')
            continue
        entries = list(visible_entries(item['entries']))
        roles = {e['menu_role']: e for e in entries if e.get('menu_role')}
        operations = {e.get('view_operation') for e in entries}
        perspective = item['projection'] == 3
        r.case(prefix+'.conditional-entries', ('camera' in roles) == perspective and
               ('background' in roles) != perspective and ('light_settings' in operations) == item['filled'])
        if perspective and 'camera' in roles:
            r.case(prefix+'.lenses', {e.get('focal_mm') for e in visible_entries(roles['camera']['children'])} == {28,50,90,130,200})
        r.case(prefix+'.hull-modes-in-corner-picker',corner_modes_match(item))
        axes = list(visible_entries(roles.get('coordinates', {}).get('children', [])))
        r.case(prefix+'.coordinate-axis-menu', [e.get('coordinate_axis') for e in axes] == [0,1,2,3] and
               [e['shortcut'] for e in axes] == ['', '', '', ''])
        r.case(prefix+'.no-redundant-entries', not any('overlay_kind' in e for e in entries) and
               not operations.intersection({'fit','zoom_in','zoom_out','lighting_enabled'}))
        r.case(prefix+'.view-inspection-and-export', {'export_pdf','save_image'} <= operations and 'print' not in operations)
        r.case(prefix+'.no-plates-entry', all(e['operation'] != 'develop_plates' for e in entries))


def run_production(r, runtime, model, out, platform, check_menus=False):
    prefix = 'production' if platform == 'offscreen' else 'production-windows'
    result = q.run_child(r,prefix,runtime/'FreeShipQt.exe',['--verify-viewport',model],out/prefix,platform=platform)
    r.data[prefix] = result
    artifacts = result.get('artifacts',{})
    if check_menus:
        if 'menu' in artifacts:
            check_menu_parity(r, artifacts['menu'], runtime)
        else:
            r.case('menu.observation',status='not_run',reason='No menu evidence was collected by the production probe.')
    if 'saved_file' not in artifacts:
        r.case(prefix+'.postconditions',status='not_run',reason='Production workflow did not complete; inspect action discovery and earlier errors.')
        return
    for name in ('model','scene','dxf'):
        r.compare(prefix+'.view-settings-keep-'+name,artifacts['after_'+name],artifacts['before_'+name])
    original=model.read_bytes()
    saved=Path(artifacts['saved_file']).read_bytes()
    if not fbm_preview_bytes.envelope(original)['enabled'] and fbm_preview_bytes.envelope(saved)['enabled']:
        r.case(prefix+'.fbm-preview-only',fbm_preview_bytes.replace(saved,enabled=False)==original)
    else:
        r.compare(prefix+'.fbm-byte-identical',artifacts['saved_file'],model)


def run(r,runtime,out):
    model=out/'private-model.fbm';shutil.copy2(q.DEFAULT_MODELS[1],model)
    with q.Service(runtime/'FreeShipDocumentService.exe',out/'service',native_linesplan=True) as s:
        response=q.require_ok(s.command('load',path=str(model),document_id=str(q.uuid.uuid4()),output=out/'load'))
        for platform in ('offscreen','windows'):
            result=q.run_child(r,platform,runtime/'qt_camera_lighting_tests.exe',[response['model']],out/platform,platform=platform)
            r.data.setdefault('render_runs',[]).append(result)
    for platform in ('offscreen','windows'):
        run_production(r, runtime, model, out, platform)
    # These existing checks exercise overlap, alpha, hit-testing, animation and
    # navigation through the same renderer, without rebuilding an old baseline.
    for prefix,exe in [('model-ui','qt_model_ui_tests.exe'),('overlays','qt_overlay_tests.exe')]:
        q.run_child(r,prefix,runtime/exe,[response['model']],out/prefix,platform='offscreen')
    requests=out/'body-only.json';requests.write_text('[]',encoding='utf8')
    q.run_child(r,'body-display',runtime/'qt_display_tests.exe',[requests],out/'body-display',platform='offscreen')
    r.case('curvature-oracle',status='not_run',reason='This suite reuses body projection/selection/cache cases only; the independent curvature oracle belongs to qt-display.')


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--runtime',type=Path);p.add_argument('--verify-deployment',type=Path);p.add_argument('--reuse-build',type=Path);p.add_argument('--output',type=Path,required=True)
    p.add_argument('--source-snapshot',action='store_true',help='Verify a retained runtime while the shared source tree advances')
    p.add_argument('--inspection-only',action='store_true',help='Exercise the production hull inspection modes and freehand picking on the isolated Windows desktop')
    p.add_argument('--model',type=Path,help='FBM for the production hull inspection replay')
    p.add_argument('--menu-only',action='store_true',help='Run the explicit FreeShip_26 Qt menu comparison with the Windows plugin');a=p.parse_args()
    runtime=(a.verify_deployment or a.runtime or q.QT/'dist').resolve();out=a.output.resolve()
    for protected in (q.QT,q.PILOT,q.common.DEFAULT_SOURCE,q.ROOT):
        if out==protected or protected in out.parents:p.error('Use private output')
    if a.inspection_only:
        out.mkdir(parents=True,exist_ok=False);r=q.Report();r.data['suite']='qt-hull-inspection'
        try:
            manifest=read(runtime/'build-manifest.json');exe=runtime/'FreeShipQt.exe'
            if a.source_snapshot:
                from qt_hydrostatics import verify_report_runtime
                r.data['runtime_verification']=verify_report_runtime(runtime,source_snapshot=True)
            else:
                assert manifest['source_sha256']==q.current_sources(q.QT)
                assert all(q.common.digest_file(runtime/k)==h for k,h in manifest['binaries_sha256'].items())
            r.data.update(app_sha256=q.common.digest_file(exe),service_sha256=q.common.digest_file(runtime/'FreeShipDocumentService.exe'))
            source=(a.model or q.DEFAULT_MODELS[1]).resolve(strict=True)
            source_hash=q.common.digest_file(source)
            work=out/'hull.fbm';shutil.copy2(source,work);probe=q.Report()
            result=q.run_child(probe,'production',exe,['--verify-viewport',work],out/'production',platform='windows')
            r.data['workflow']=result
            required={'dense-pan-matches-full-render','dense-pan-reuses-face-projections','dense-coverage-pan-round-trip','wireframe-edge-colors-follow-crease-flag','existing-face-filled-loose-loop-white','white-opening-occludes-rear-face','near-face-occludes-white-opening','unclosed-wire-keeps-rear-face-visible','stroke-selects-crossed-edges-only','stroke-selects-crossed-faces-only','cancelled-stroke-preserves-selection','view-settings-do-not-edit-document',
                      'mode-buttons-anchor-at-four-inner-corners','click-opens-each-view-mode-popup','mode-picker-updates-only-its-view-and-icon'}
            observed={case['name']:case['status'] for case in result['cases']}
            required.update(f'legend-along-inner-edge-{i}' for i in range(4))
            required.update(f'legend-text-matches-display-menu-{i}' for i in range(4))
            required.add('inspect-faces-net-shows-covered-control-edge')
            required.update({'developer-gates-palette-review',
                             'developer-palettes-recolor-all-four-views',
                             'developer-palette-restores-current',
                             'developer-palette-keeps-export-and-document'})
            required.update(f'palette-inks-match-{key}' for key in ('copper', 'cobalt', 'pine'))
            required.update({'selection-buttons-stack-inward-from-display-buttons',
                             'selection-menus-and-number-keys-change-one-viewport',
                             'selection-popup-number-keys-switch-repeatedly-in-own-viewport',
                             'selection-popup-escape-closes-and-keeps-mode',
                             'layer-mode-click-selects-all-visible-faces-in-layer'})
            required.update({'wireframe-still-displays-auxiliary-lines',
                             'legacy-line-mode-restores-as-wireframe',
                             'wireframe-auxiliary-colors-and-sections-are-not-edges',
                             'wireframe-shares-section-color',
                             'wireframe-section-legend-follows-visible-sections',
                             'wireframe-edge-legend-selects-visible-layer-edges-by-type',
                             'wireframe-edge-legend-replaces-selection-including-offscreen-edges',
                             'wireframe-edge-legend-only-interactive-while-displayed',
                             'wireframe-mirrored-edges-follow-crease-pattern',
                             'wireframe-keeps-boundary-crease-and-loose-edge-pickable',
                             'mesh-selects-faces-on-entry-and-keeps-display-for-all-pickers',
                             'mesh-exit-restores-picker-if-unchanged',
                             'mesh-picks-edges-and-points-without-leaving-display-mode',
                             'mesh-transform-handle-requires-visible-control-net',
                             'transform-editor-requires-visible-control-net',
                             'transform-input-width-is-stable-from-first-selection',
                             'transform-input-width-animates-with-edited-text'})
            required.update({'inspect-faces-sloped-near-border','inspect-faces-sloped-covered-border'})
            required.update({'ctrl-stroke-adds-edge', 'ctrl-stroke-adds-face', 'ctrl-box-keeps-point-outside-box'})
            for kind in ('point', 'edge', 'face'):
                required.update(f'{kind}-{case}' for case in ('ctrl-click-adds','ctrl-click-removes','shift-click-is-not-additive'))
                required.add(f'repeat-click-properties-{kind}')
            required.update({'point-property-icons', 'edge-property-icons', 'face-property-icons'})
            required.update(f'point-properties-language-{language}' for language in LANGUAGES)
            required.update(f'{mode}-{check}' for mode in ('inspect_faces','wireframe')
                            for check in ('keeps-selected-point-with-net-off','shows-unselected-net-points'))
            for name in sorted(required):r.case(name,observed.get(name)=='pass',observed=observed.get(name))
            menu_path=result['artifacts'].get('menu')
            if menu_path:
                languages=read(menu_path).get('languages', [])
                check_global_surface_controls(r, languages)
                if not a.source_snapshot or any('button_text' in button for entry in languages for button in entry.get('toolbar', [])):
                    check_toolbar_captions(r, languages, runtime)
                modes={entry['id']: [corner_modes_match(view) for view in entry.get('viewports',[])] for entry in languages}
                r.case('corner-menu-icons-and-no-duplicated-context-entry',
                       set(modes)==set(LANGUAGES) and
                       all(len(checks)==8 and all(checks) for checks in modes.values()),observed=modes)
                orders = [[entry.get('view_operation') for entry in visible_entries(view.get('display_modes', []))]
                          for entry in languages for view in entry.get('viewports', [])]
                r.case('corner-menu-mesh-faces-at-bottom',
                       bool(orders) and all(order[-1:] == ['inspect_faces'] for order in orders),
                       observed=orders)
                labels = {'inspect_faces': '网格面', 'shade_2': '可展性'}
                chinese = next((entry for entry in languages if entry['id'] == 'zh'), {})
                chinese_modes = [{action['view_operation']: action['text']
                                  for action in visible_entries(view.get('display_modes', []))
                                  if action.get('view_operation') in labels}
                                 for view in chinese.get('viewports', [])]
                r.case('corner-menu-uses-short-mode-names', len(chinese_modes) == 8 and
                       all(mode == labels for mode in chinese_modes), observed=chinese_modes)
            else:r.case('corner-menu-icons-and-no-duplicated-context-entry',status='not_run',reason='No menu observation was produced.')
            r.case('production-workflow-completed',not result['error'] and result['status'] in ('partial','pass') and not any(v in ('fail','error') for v in observed.values()))
            r.compare('unchanged-fbm',result['artifacts']['saved_file'],work)
            r.case('source-fbm-unchanged',q.common.digest_file(source)==source_hash,source=str(source))
            section_model=out/'hull-with-sections.fbm'
            shutil.copy2(q.ROOT/'fixtures/parity-models/FREE!ship demo 3.fbm',section_model)
            for phase in ('write','read'):
                restart=q.run_child(probe,'restart-'+phase,exe,['--verify-viewport-restart',section_model,out/'user-preferences.json',phase],out/('restart-'+phase),platform='windows')
                cases={item['name']:item['status'] for item in restart['cases']}
                expected={*(f'persist-mode-{i}' for i in range(4)),'persist-camera-light-axis','persist-visible_0','persist-control_net','persist-section_3','persist-overlay_grid','persist-grid-on-model-load','persist-topbar-both_sides','persist-topbar-show_curvature','persist-topbar-show_normals'}
                expected.update(f'persist-viewport-selection-mode-{i}' for i in range(4))
                r.case('process-restart-'+phase,not restart['error'] and all(cases.get(key)=='pass' for key in expected),observed=cases)

        except Exception as error:r.case('execution',status='error',reason=str(error))
        editing.write_report(r,out);return int(r.data['status']!='pass')
    out.mkdir(parents=True,exist_ok=False);r=q.Report();r.data.update(suite='qt-menu-parity' if a.menu_only else 'qt-viewport',runtime=str(runtime),limitations=[
        'Hidden production actions and renderers do not establish desktop input or visual acceptance.',
        'Image timings include readback; they are not display frame rate.',
        'Camera and light settings are view-local. Restart persistence is exercised by qt-hull-inspection.',
        'Gaussian curvature, zebra stripes and developability shading are outside this suite.']);sources=q.current_sources(q.QT);start=time.perf_counter()
    models=q.DEFAULT_MODELS[:2] if a.menu_only else q.DEFAULT_MODELS
    protected={path:q.common.digest_file(path) for path in models};r.data['test_sources_sha256']={n:q.common.digest_file(q.ROOT/n) for n in ('qt_viewport.py','qt/camera_lighting_tests.cpp','qt_migration.py','run_tests.py')}
    try:
        manifest=read(runtime/'build-manifest.json');q.validate_test_manifest(manifest)
        if {k.replace('\\','/'):v for k,v in manifest['source_sha256'].items()}!=sources:raise RuntimeError('Stale runtime source manifest')
        if any(q.common.digest_file(runtime/n)!=h for n,h in manifest['binaries_sha256'].items()):raise RuntimeError('Runtime hash mismatch')
        r.case('runtime-manifest',True)
        if a.menu_only:
            model=out/'private-model.fbm';shutil.copy2(q.DEFAULT_MODELS[1],model)
            run_production(r,runtime,model,out,'windows',check_menus=True)
            topology_model=out/'private-topology.fbm';shutil.copy2(q.DEFAULT_MODELS[0],topology_model)
            r.data['topology-windows']=q.run_child(r,'topology-windows',runtime/'FreeShipQt.exe',
                ['--verify-topology',topology_model],out/'topology-windows',platform='windows')
        else:run(r,runtime,out)
        r.case('protected-models-unchanged',all(q.common.digest_file(path)==h for path,h in protected.items()));r.case('source-stable',q.current_sources(q.QT)==sources)
        r.case('runtime-unchanged',all(q.common.digest_file(runtime/n)==h for n,h in manifest['binaries_sha256'].items()))
    except Exception as error:r.case('execution',status='error',reason=f'{type(error).__name__}: {error}')
    r.case('desktop-acceptance',status='not_run',reason='Hidden windows and OpenGL contexts do not establish desktop input or visual acceptance.');r.data['elapsed_s']=time.perf_counter()-start;editing.write_report(r,out)
    print(json.dumps(dict(counts=r.data['counts'],report=str(out/'report.json'))));return int(bool(r.data['counts']['fail'] or r.data['counts']['error']))


if __name__=='__main__':raise SystemExit(main())
