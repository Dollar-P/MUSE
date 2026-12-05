"""Run from MUSE/esp32. Preserve enterprise Wi-Fi credentials and unrelated Kconfig settings."""
from pathlib import Path
import re
import shutil
from datetime import datetime

root = Path(__file__).resolve().parent
src = root.parent / 'camera_test' / 'sdkconfig'
dst = root / 'sdkconfig'
pattern = re.compile(r'^(?:# )?(CONFIG_[A-Z0-9_]+)(?:=| is not set)')

def selected(key):
    return (key == 'CONFIG_SPIRAM' or key.startswith(('CONFIG_SPIRAM_', 'CONFIG_ESPTOOLPY_FLASHSIZE',
            'CONFIG_ESPTOOLPY_FLASHMODE', 'CONFIG_ESPTOOLPY_FLASHFREQ',
            'CONFIG_ESP32S3_DATA_CACHE_', 'CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ')))

def key_of(line):
    match = pattern.match(line)
    return match.group(1) if match else ''

def merge(original, camera):
    hardware = {key_of(line): line for line in camera.splitlines() if selected(key_of(line))}
    for required in ('CONFIG_SPIRAM=y', 'CONFIG_SPIRAM_MODE_OCT=y', 'CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y'):
        if required not in hardware.values():
            raise ValueError(f'Camera sdkconfig missing expected setting: {required}')
    lines = [line for line in original.splitlines() if not selected(key_of(line))]
    # Only change the standard small single-app layout. Do not replace custom/OTA layouts.
    if 'CONFIG_PARTITION_TABLE_SINGLE_APP=y' in lines:
        changes = {'CONFIG_PARTITION_TABLE_SINGLE_APP': '# CONFIG_PARTITION_TABLE_SINGLE_APP is not set',
                   'CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE': 'CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=y',
                   'CONFIG_PARTITION_TABLE_FILENAME': 'CONFIG_PARTITION_TABLE_FILENAME="partitions_singleapp_large.csv"'}
        lines = [line for line in lines if key_of(line) not in changes] + list(changes.values())
    return '\n'.join(lines + ['', '# MUSE camera hardware settings', *hardware.values(), ''])

if __name__ == '__main__':
    original = dst.read_text(encoding='utf-8')
    camera = src.read_text(encoding='utf-8')
    updated = merge(original, camera)
    backup = root / ('sdkconfig.before_camera_' + datetime.now().strftime('%Y%m%d_%H%M%S'))
    shutil.copy2(dst, backup)
    dst.write_text(updated, encoding='utf-8')
    print('Camera hardware configuration copied; unrelated settings preserved.')
    print('Local backup:', backup.name, '(may contain credentials; do not commit)')
