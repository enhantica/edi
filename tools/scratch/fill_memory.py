"""Hold all memory but the given number of megabytes, with bytes that do not compress."""

import os
import subprocess
import sys
import time

total = int(subprocess.check_output(['sysctl', '-n', 'hw.memsize'])) >> 20
held = [bytearray(os.urandom(1 << 20)) for _ in range(max(0, total - int(sys.argv[1])))]
print('holding', len(held), 'of', total, 'MB', flush=True)
while True:
    for block in held:
        block[0] = (block[0] + 1) % 256
    time.sleep(1)
