# VGA text mode helpers for functional tests.
#
# SPDX-License-Identifier: GPL-2.0-or-later

import time


class VgaText:
    '''80x25 VGA text screen of a running test.'''

    COLS, ROWS = 80, 25
    COLOUR_BASE = 0xb8000      # guest physical address on a x86 PC

    def __init__(self, test, base=COLOUR_BASE):
        '''@base is the guest physical address of the text buffer.'''
        self.test = test
        self.base = base

    def read_memory(self):
        '''Return the text buffer: a (character, attribute) pair per cell.'''
        path = self.test.scratch_file('vga-text.bin')
        self.test.vm.cmd('pmemsave', val=self.base,
                         size=self.ROWS * self.COLS * 2, filename=path)
        with open(path, 'rb') as fobj:
            return fobj.read()

    def text_lines(self):
        '''Return the 25 text rows, with trailing blanks removed.'''
        chars = self.read_memory()[::2].decode('cp437')
        # Code page 437 shows 00h and FFh (decoded as U+00A0) as blanks
        return [chars[i:i + self.COLS].rstrip(' \0\xa0')
                for i in range(0, len(chars), self.COLS)]

    def wait_for_line(self, line, count=1, timeout=60):
        '''
        Wait until at least @count text rows are exactly @line.
        Fail the test after @timeout seconds.
        '''
        self._wait_for(lambda: self.text_lines().count(line) >= count,
                       f'{count} x {line!r}', timeout)

    def _wait_for(self, is_done, what, timeout):
        deadline = time.monotonic() + timeout
        while not is_done():
            if time.monotonic() > deadline:
                screen = '\n'.join(self.text_lines()).rstrip()
                self.test.fail(f'timed out waiting for {what}, '
                               f'screen is:\n{screen}')
            time.sleep(0.5)
