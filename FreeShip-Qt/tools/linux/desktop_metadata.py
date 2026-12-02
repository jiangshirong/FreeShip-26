"""Install localized Linux desktop descriptions in a Debian or Flatpak staging tree."""
import configparser
import shutil
import sys
import xml.etree.ElementTree as ET
from pathlib import Path


HERE = Path(__file__).resolve().parent
MIME_NAMESPACE = 'http://www.freedesktop.org/standards/shared-mime-info'
FBM_TYPE = 'application/x-freeship-fbm'
LANG = '{http://www.w3.org/XML/1998/namespace}lang'


def read_desktop(path):
    document = configparser.ConfigParser(delimiters=('=',), interpolation=None)
    document.optionxform = str
    document.read_string(path.read_text(encoding='utf-8'))
    return document


def install(share, desktop_id, overrides=None):
    template = HERE / 'freeship26.desktop'
    desktop_path = share / 'applications' / (desktop_id + '.desktop')
    desktop_path.parent.mkdir(parents=True, exist_ok=True)
    desktop = read_desktop(template)
    if desktop_path.exists():
        # Inherited Flatpak packages can have extra launcher keys and desktop actions.
        translations = desktop['Desktop Entry']
        desktop = read_desktop(desktop_path)
        for key, value in translations.items():
            if key.split('[', 1)[0] in ('GenericName', 'Comment'):
                desktop['Desktop Entry'][key] = value
    if overrides:
        desktop['Desktop Entry'].update(overrides)
    with desktop_path.open('w', encoding='utf-8', newline='\n') as output:
        desktop.write(output, space_around_delimiters=False)

    template = HERE / 'freeship26-mime.xml'
    mime_path = share / 'mime/packages' / (desktop_id + '.xml')
    mime_path.parent.mkdir(parents=True, exist_ok=True)
    if not mime_path.exists():
        shutil.copyfile(template, mime_path)
        return

    # Update the FBM descriptions while retaining file recognition rules.
    ET.register_namespace('', MIME_NAMESPACE)
    query = f'{{{MIME_NAMESPACE}}}mime-type[@type="{FBM_TYPE}"]'
    document = ET.parse(mime_path)
    target = document.getroot().find(query)
    if target is None:
        raise ValueError(f'{mime_path} has no {FBM_TYPE} definition')
    tag = f'{{{MIME_NAMESPACE}}}comment'
    comments = {node.get(LANG): node for node in target.findall(tag)}
    for translated in ET.parse(template).getroot().find(query).findall(tag):
        current = comments.get(translated.get(LANG))
        if current is None:
            target.append(translated)
        else:
            current.text = translated.text
    ET.indent(document, space='  ')
    document.write(mime_path, encoding='utf-8', xml_declaration=True)


if __name__ == '__main__':
    install(Path(sys.argv[1]), sys.argv[2])
