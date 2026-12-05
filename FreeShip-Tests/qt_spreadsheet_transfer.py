"""Exercise private Qt clipboard, load paste, and typed report workbooks."""
import argparse
import json
from pathlib import Path
import shutil
import zipfile

from openpyxl import load_workbook
import qt_editing as editing
import qt_migration as qt
from private_desktop import require_private_desktop
from qt_hydrostatics import production_request


def workbook(report, label, path):
    with zipfile.ZipFile(path) as package:
        report.case(label + '.package-crc', package.testzip() is None)
    with path.open('rb') as source:
        book = load_workbook(source, data_only=False)
        for index, sheet in enumerate(book, 1):
            report.case(f'{label}.sheet-{index}-fits-and-styles-columns',
                        sheet['A1'].font.bold and sheet['A1'].fill.patternType == 'solid'
                        and sheet['A1'].alignment.wrap_text and sheet.freeze_panes == 'A2'
                        and len(sheet.column_dimensions) == sheet.max_column
                        and all(10 <= column.width <= 78 and column.customWidth
                                for column in sheet.column_dimensions.values()))
        result, conditions = [list(page.values) for page in book]
        if label == 'transfer':
            results_sheet, conditions_sheet = book.worksheets
            long_note = conditions_sheet['B3']
            report.case('transfer.width-covers-header-and-long-chinese-cell-wraps',
                        results_sheet.column_dimensions['C'].width >= 24
                        and results_sheet.column_dimensions['A'].width > results_sheet.column_dimensions['D'].width
                        and conditions_sheet.column_dimensions['B'].width == 78
                        and long_note.value == '静水力计算沿用当前模型的几何和单位。'*15+'\nSecond line'
                        and long_note.alignment.wrap_text and conditions_sheet.row_dimensions[3].height >= 70
                        and results_sheet['C2'].alignment.horizontal == 'right')
        book.close()
    report.case(label + '.typed-results', len(result) > 1 and
                any(isinstance(cell, (int, float)) for row in result[1:] for cell in row))
    report.case(label + '.separate-conditions', len(conditions) > 1)
    return result, conditions


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', required=True, type=Path)
    p.add_argument('--runtime', required=True, type=Path)
    a = p.parse_args()
    require_private_desktop()
    out, runtime = a.output.resolve(), a.runtime.resolve()
    out.mkdir(parents=True, exist_ok=False)
    report = qt.Report()
    report.data['suite'] = 'qt-spreadsheet-transfer'
    try:
        manifest_path = runtime/'build-manifest.json'
        manifest = json.loads(manifest_path.read_bytes())
        report.data['runtime_manifest_sha256'] = qt.common.digest_file(manifest_path)
        for name in ('FreeShipQt.exe', 'qt_spreadsheet_transfer_tests.exe'):
            if qt.common.digest_file(runtime/name) != manifest['binaries_sha256'][name]:
                raise ValueError('Workbook probe binary differs from the runtime manifest.')
        qt.run_child(report, 'transfer', runtime/'qt_spreadsheet_transfer_tests.exe',
                     [], out/'transfer', platform='offscreen')
        with (out/'transfer/selected.xlsx').open('rb') as source:
            book = load_workbook(source)
            selected = list(book.active.values)
            book.close()
        report.case('transfer.selection-workbook-has-only-picked-rows-and-columns',
                    selected[0] == ('Draft (m)', 'Centre of buoyancy (m) X', 'Code')
                    and len(selected) == 3 and selected[1][0] == 1.01234567890123
                    and selected[2][1] is None)
        results, _ = workbook(report, 'transfer', out/'transfer/table.xlsx')
        report.case('transfer.literal-formula-like-text-and-precision',
                    results[1][0] == 1.01234567890123 and results[1][3] == '=12+4')
        with (out/'transfer/table.xlsx').open('rb') as source:
            book = load_workbook(source, read_only=True)
            report.case('transfer.formula-like-name-is-stored-as-text', book['Results']['D2'].data_type == 's')
            book.close()
        model = out/'sample.fbm'
        shutil.copy2(qt.DEFAULT_MODELS[0], model)
        request = production_request(model, out/'hydro-input', 'table', spreadsheet_export=True)
        hydro = qt.run_child(report, 'hydro', runtime/'FreeShipQt.exe',
                             ['--verify-hydro', request], out/'hydro', platform='windows')
        if 'report_xlsx' in hydro.get('artifacts', {}):
            rows, _ = workbook(report, 'hydro', Path(hydro['artifacts']['report_xlsx']))
            data = json.loads(Path(hydro['artifacts']['report_json']).read_bytes())
            report.case('hydro.drafts-match-calculation', len(rows) == len(data['rows'])+1 and
                        any(all(row[col] == item['draft'] for row, item in zip(rows[1:], data['rows']))
                            for col in range(len(rows[0]))))
        else:
            report.case('hydro.workbook-generated', False)
        request = out/'wind.json'
        request.write_text(json.dumps(dict(model=str(model), spreadsheet_export=True,
                           inputs=dict(calculator='wind', values={'Edit9':13,'Edit8':10}))), encoding='utf8')
        wind = qt.run_child(report, 'performance', runtime/'FreeShipQt.exe',
                             ['--verify-performance', request], out/'performance', platform='windows')
        if 'report_xlsx' in wind.get('artifacts', {}):
            workbook(report, 'performance', Path(wind['artifacts']['report_xlsx']))
        else:
            report.case('performance.workbook-generated', False)
    except Exception as error:
        report.case('execution', status='error', reason=str(error))
    report.case('physical-excel-paste', status='not_run', reason='Only the private Qt clipboard and an independent workbook reader were used.')
    editing.write_report(report, out)
    print(json.dumps(report.data['counts']))
    return int(bool(report.data['counts']['fail'] or report.data['counts']['error']))


if __name__ == '__main__':
    raise SystemExit(main())
