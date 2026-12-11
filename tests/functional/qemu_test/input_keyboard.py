# Type text into the guest with QMP send-key, for functional tests.
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Characters typed with Shift, as the qcode of their unshifted key
SHIFTED = {'&': '7', '"': 'apostrophe', ':': 'semicolon'}
# Other characters that are not a single letter or digit, as qcodes
UNSHIFTED = {' ': 'spc', '\n': 'ret', ',': 'comma', '.': 'dot',
             '=': 'equal', '-': 'minus', '/': 'slash'}


def keyboard_type_text(vm_handle, text):
    '''Send @text one character at a time, US keyboard layout only.'''
    for char in text:
        if char in SHIFTED:
            keys = ['shift', SHIFTED[char]]
        elif char in UNSHIFTED:
            keys = [UNSHIFTED[char]]
        elif char.isascii() and char.isalnum():
            keys = ['shift', char.lower()] if char.isupper() else [char]
        else:
            raise ValueError(f'cannot type {char!r}')
        vm_handle.cmd('send-key',
                      keys=[{'type': 'qcode', 'data': k} for k in keys])
