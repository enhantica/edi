"""Print what each crash report of this machine says: the reason and the stack of the thread that crashed."""

import json
import sys
from pathlib import Path

found = 0
for folder in (Path.home() / 'Library/Logs/DiagnosticReports', Path('/Library/Logs/DiagnosticReports')):
    for file in sorted(folder.glob('*.ips')) if folder.exists() else []:
        try:
            _, body = file.read_text(errors='replace').split('\n', 1)
            report = json.loads(body)
        except (OSError, ValueError) as error:
            print(file.name, 'unreadable', error)
            continue
        if 'threads' not in report or not str(report.get('procName', '')).lower().startswith(('easydiff', 'edi')):
            continue
        found += 1
        print('\n==', file.name, json.dumps(report.get('exception')), json.dumps(report.get('termination')))
        print(report.get('vmRegionInfo', '')[:600], report.get('asi', ''))
        thread = report['threads'][report.get('faultingThread', 0)]
        print('thread', report.get('faultingThread'), thread.get('name', ''), thread.get('queue', ''))
        for frame in thread.get('frames', [])[:45]:
            image = report['usedImages'][frame['imageIndex']]
            print('  ', image.get('name'), frame.get('symbol', hex(frame.get('imageOffset', 0))), frame.get('symbolLocation', ''))
print('crash reports of the app:', found)
sys.exit(0)
