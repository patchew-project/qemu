#!/usr/bin/env python3
#
# Test the user mode network host forwarding QMP commands
#
# SPDX-License-Identifier: GPL-2.0-or-later

import logging
import os
import socket
import sys

from qemu.machine.machine import VMLaunchFailure
from qemu.qmp import QMPError

from qemu_test import QemuSystemTest
from qemu_test.ports import Ports


class QmpTrace(logging.Handler):
    '''Print QMP messages (this includes HMP, sent via
    human-monitor-command) to stderr, except for the query-commands
    exchange done by every VM launch.'''
    skip_reply = False

    def emit(self, record):
        msg = record.getMessage()
        if record.funcName == '_cb_outbound':
            self.skip_reply = '"query-commands"' in msg
            if not self.skip_reply:
                print(msg, file=sys.stderr)
        elif record.funcName == '_cb_inbound':
            if self.skip_reply:
                self.skip_reply = False
            else:
                print(msg, file=sys.stderr)


def slirp_version():
    version = os.environ.get('QEMU_TEST_SLIRP_VERSION')
    if not version:
        return None
    return tuple(int(x) for x in version.split('.')[:3])


def inet(addr, port):
    return {'type': 'inet', 'host': addr, 'port': str(port)}


def unix(path):
    return {'type': 'unix', 'path': path}


def guest(addr, port):
    return {'host': addr, 'port': str(port)}


class NetdevUserHostFwd(QemuSystemTest):
    '''Test the user mode network host forwarding QMP commands.'''

    def setUp(self):
        super().setUp()
        self.require_netdev('user')
        self.set_machine('none')
        # Trace one subtest: QEMU_TEST_VERBOSE_QMP=1 meson test --interactive
        #   func-x86_64-netdev_user_hostfwd
        #   --test-args NetdevUserHostFwd.test_add_remove
        if os.environ.get('QEMU_TEST_VERBOSE_QMP'):
            qmplog = logging.getLogger('qemu.qmp')
            handler = QmpTrace()
            qmplog.addHandler(handler)
            self.addCleanup(qmplog.removeHandler, handler)

    def query(self, netdev_id='vnet'):
        res = self.vm.cmd('query-netdev-user-hostfwd', id=netdev_id)
        self.assertEqual(len(res), 1)
        self.assertEqual(res[0]['id'], netdev_id)
        return res[0]['hostfwd']

    def require_slirp(self, minimum, feature):
        # Without a known version, run the test
        version = slirp_version()
        if version and version < minimum:
            self.skipTest('libslirp %s lacks %s' %
                          ('.'.join(map(str, version)), feature))

    def require_assigned_port(self):
        self.require_slirp((4, 10), 'assigned host port reporting')

    def hmp(self, command_line):
        return self.vm.cmd('human-monitor-command', command_line=command_line)

    def add(self, host, guest_port=22, netdev_id='vnet', protocol=None,
            guest_addr=''):
        hostfwd = {'host': host, 'guest': guest(guest_addr, guest_port)}
        if protocol:
            hostfwd['protocol'] = protocol
        return self.vm.cmd('netdev-user-hostfwd-add', id=netdev_id,
                           hostfwd=hostfwd)

    def remove(self, host, netdev_id='vnet', protocol=None):
        args = {'id': netdev_id, 'host': host}
        if protocol:
            args['protocol'] = protocol
        self.vm.cmd('netdev-user-hostfwd-remove', **args)

    def add_unix(self, path, guest_port=22, netdev_id='vnet'):
        self.require_slirp((4, 7), 'Unix socket host forwarding')
        return self.add(unix(path), guest_port, netdev_id)

    def assert_listening_unix(self, path):
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.settimeout(10)
            s.connect(path)

    def test_cmdline(self):
        '''Report effective addresses and ports of -netdev hostfwd rules.'''
        self.require_assigned_port()
        self.vm.add_args('-netdev',
                         'user,id=vnet,dhcpstart=10.0.2.20,'
                         'hostfwd=tcp:127.0.0.1:0-:22,'
                         'hostfwd=udp::0-10.0.2.15:53')
        self.vm.launch()

        tcp, udp = sorted(self.query(), key=lambda r: r['protocol'])
        self.assertEqual(tcp['protocol'], 'tcp')
        self.assertEqual(udp['protocol'], 'udp')

        self.assertEqual(tcp['host']['type'], 'inet')
        self.assertEqual(tcp['host']['host'], '127.0.0.1')
        self.assertGreater(int(tcp['host']['port']), 0)
        # An empty guest address is reported as the DHCP start address
        self.assertEqual(tcp['guest'], guest('10.0.2.20', 22))

        self.assertEqual(udp['host']['host'], '0.0.0.0')
        self.assertGreater(int(udp['host']['port']), 0)
        self.assertEqual(udp['guest'], guest('10.0.2.15', 53))

        # The reported port is the one QEMU is listening on
        with socket.create_connection(('127.0.0.1',
                                       int(tcp['host']['port'])),
                                      timeout=10):
            pass

    def test_add_remove(self):
        '''Add and remove a TCP rule, also with conflicts and repeats.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        self.assertEqual(self.query(), [])

        with Ports() as ports:
            port = ports.find_free_port()
            host = inet('127.0.0.1', port)
            added = self.add(host)
        self.assertEqual(added, {'protocol': 'tcp', 'host': host,
                                 'guest': guest('10.0.2.15', 22)})
        self.assertEqual(self.query(), [added])

        # The host port is taken now
        with self.assertRaises(QMPError):
            self.add(host, guest_port=23)
        self.assertEqual(len(self.query()), 1)

        self.remove(host)
        self.assertEqual(self.query(), [])
        with self.assertRaises(QMPError):
            self.remove(host)

        # The port is free again
        self.add(host, guest_port=23)
        self.assertEqual(self.query()[0]['host']['port'], str(port))

    def test_read_back_with_existing_rules(self):
        '''Report assigned ports of added rules next to command line rules.'''
        self.require_assigned_port()
        self.vm.add_args('-netdev', 'user,id=vnet,hostfwd=tcp:127.0.0.1:0-:22')
        self.vm.launch()
        first = self.query()[0]['host']['port']

        added = self.add(inet('127.0.0.1', 0), guest_port=80)
        rules = {r['guest']['port']: r for r in self.query()}
        self.assertEqual(set(rules), {'22', '80'})
        self.assertEqual(rules['80'], added)
        self.assertEqual(rules['22']['host']['port'], first)
        self.assertNotEqual(added['host']['port'], '0')
        self.assertNotEqual(added['host']['port'], first)
        for rule in rules.values():
            with socket.create_connection(('127.0.0.1',
                                           int(rule['host']['port'])),
                                          timeout=10):
                pass

    def test_udp_add_remove(self):
        '''Add and remove a UDP rule with an assigned port.'''
        self.require_assigned_port()
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()

        added = self.add(inet('', 0), guest_port=53, protocol='udp')
        rules = self.query()
        self.assertEqual(rules, [added])
        self.assertEqual(added['protocol'], 'udp')
        self.assertEqual(added['host']['host'], '0.0.0.0')
        self.assertGreater(int(added['host']['port']), 0)

        # Without the protocol, a TCP rule would be removed
        with self.assertRaises(QMPError):
            self.remove(added['host'])
        self.remove(added['host'], protocol='udp')
        self.assertEqual(self.query(), [])

    def test_query_all(self):
        '''Query all user netdevs at once.'''
        with Ports() as ports:
            port = ports.find_free_port()
            self.vm.add_args('-netdev',
                             f'user,id=vnet,hostfwd=tcp:127.0.0.1:{port}-:22',
                             '-netdev', 'user,id=vnet2')
            self.vm.launch()

        res = {n['id']: n['hostfwd'] for n in
               self.vm.cmd('query-netdev-user-hostfwd')}
        self.assertEqual(set(res), {'vnet', 'vnet2'})
        self.assertEqual(len(res['vnet']), 1)
        self.assertEqual(res['vnet2'], [])

    def test_unix(self):
        '''Add and remove a Unix domain socket rule.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        path = os.path.join(self.socket_dir().name, 'fwd.sock')

        added = self.add_unix(path)
        self.assertEqual(added, {'protocol': 'tcp', 'host': unix(path),
                                 'guest': guest('10.0.2.15', 22)})
        self.assertEqual(self.query(), [added])
        self.assert_listening_unix(path)

        # A path used by another rule is rejected and left alone
        with self.assertRaises(QMPError):
            self.add_unix(path, guest_port=23)
        self.assertEqual(len(self.query()), 1)
        self.assert_listening_unix(path)

        self.remove(unix(path))
        self.assertEqual(self.query(), [])
        with self.assertRaises(QMPError):
            self.remove(unix(path))

        # A leftover socket file can be reused
        self.add_unix(path)
        self.assert_listening_unix(path)

    def test_unix_relative(self):
        '''Resolve a relative Unix socket path in QEMU's working directory.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        sock_dir = self.socket_dir().name
        cwd = os.getcwd()
        os.chdir(sock_dir)
        try:
            self.vm.launch()
        finally:
            os.chdir(cwd)
        path = os.path.join(sock_dir, 'rel.sock')

        # A relative path is resolved against QEMU's working directory
        added = self.add_unix('rel.sock')
        self.assertEqual(added['host'], unix(path))
        self.assertEqual(self.query(), [added])
        self.assert_listening_unix(path)

        # and matches the same rule as the absolute path
        with self.assertRaises(QMPError):
            self.add_unix(path, guest_port=23)
        self.remove(unix('rel.sock'))
        self.assertEqual(self.query(), [])

    def test_unix_stale_socket(self):
        '''Replace a stale socket file left by a previous listener.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        path = os.path.join(self.socket_dir().name, 'stale.sock')
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.bind(path)

        self.add_unix(path)
        self.assertEqual(len(self.query()), 1)
        self.assert_listening_unix(path)

    def test_unix_not_a_socket(self):
        '''Refuse to replace a regular file with a Unix socket.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        path = os.path.join(self.socket_dir().name, 'file')
        with open(path, 'w', encoding='utf-8') as f:
            f.write('keep')

        with self.assertRaises(QMPError):
            self.add_unix(path)
        self.assertEqual(self.query(), [])
        with open(path, encoding='utf-8') as f:
            self.assertEqual(f.read(), 'keep')

    def test_hmp(self):
        '''Add and remove an inet rule with the HMP commands.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        self.skipTestIfNoHMP()

        with Ports() as ports:
            port = ports.find_free_port()
            rule = f'tcp:127.0.0.1:{port}'
            self.assertEqual(self.hmp(f'hostfwd_add vnet {rule}-:22'), '')
        self.assertEqual(self.query()[0]['host']['port'], str(port))
        self.assertEqual(self.hmp(f'hostfwd_remove vnet {rule}'),
                         f'host forwarding rule for {rule} removed\r\n')
        self.assertEqual(self.hmp(f'hostfwd_remove vnet {rule}'),
                         f'host forwarding rule for {rule} not found\r\n')

        self.assertIn('Bad host port', self.hmp('hostfwd_add vnet tcp::-:22'))
        self.assertEqual(self.query(), [])

    def test_hmp_unix(self):
        '''Remove a Unix socket rule with the HMP hostfwd_remove.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        self.skipTestIfNoHMP()
        path = os.path.join(self.socket_dir().name, 'hmp.sock')
        self.add_unix(path)

        self.assertEqual(self.hmp(f'hostfwd_remove vnet unix:{path}'),
                         f'host forwarding rule for unix:{path} removed\r\n')
        self.assertEqual(self.query(), [])

    def test_errors(self):
        '''Reject invalid netdevs, addresses, ports and unsupported options.'''
        self.vm.add_args('-netdev', 'user,id=vnet',
                         '-netdev', 'socket,id=sock,listen=127.0.0.1:0')
        self.vm.launch()

        for netdev_id in ('nonexistent', 'sock'):
            with self.assertRaises(QMPError):
                self.add(inet('', 0), netdev_id=netdev_id)
            with self.assertRaises(QMPError):
                self.vm.cmd('query-netdev-user-hostfwd', id=netdev_id)

        bad = [
            ({'host': inet('bogus', 0)}, 'Bad host address'),
            ({'host': inet('localhost', 0)}, 'Bad host address'),
            ({'host': inet('', 'ssh')}, 'Bad host port'),
            ({'host': inet('', 65536)}, 'Bad host port'),
            ({'host': inet('', -1)}, 'Bad host port'),
            ({'host': inet('', 0), 'guest': guest('bogus', 22)},
             'Bad guest address'),
            ({'host': inet('', 0), 'guest': guest('', 0)}, 'Bad guest port'),
            ({'host': inet('', 0), 'guest': guest('', 'ssh')},
             'Bad guest port'),
            ({'host': inet('', 0), 'guest': guest('', 65536)},
             'Bad guest port'),
            ({'host': {**inet('', 0), 'to': 10}}, 'Unsupported'),
            ({'host': {**inet('', 0), 'ipv4': True}}, 'Unsupported'),
            ({'host': {**inet('', 0), 'keep-alive': True}}, 'Unsupported'),
            ({'host': {'type': 'vsock', 'cid': '2', 'port': '22'}},
             'Unsupported host address type'),
            ({'host': {'type': 'fd', 'str': '0'}},
             'Unsupported host address type'),
        ]
        version = slirp_version()
        if not version or version >= (4, 7):
            bad += [
                ({'host': unix('')}, 'Missing unix socket path'),
                ({'host': unix('x.sock'), 'protocol': 'udp'},
                 'protocol tcp'),
            ]
        for hostfwd, reason in bad:
            hostfwd = {'guest': guest('', 22), **hostfwd}
            with self.assertRaisesRegex(QMPError, reason, msg=hostfwd):
                self.vm.cmd('netdev-user-hostfwd-add', id='vnet',
                            hostfwd=hostfwd)
        self.assertEqual(self.query(), [])

    def test_numeric(self):
        '''Accept the numeric option of the host address.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()

        with Ports() as ports:
            port = ports.find_free_port()
            added = self.add({**inet('127.0.0.1', port), 'numeric': True})
        self.assertEqual(self.query(), [added])
        self.remove(inet('127.0.0.1', port))
        self.assertEqual(self.query(), [])

    def test_remove_stops_listening(self):
        '''Stop listening on the host address once a rule is removed.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        path = os.path.join(self.socket_dir().name, 'gone.sock')

        with Ports() as ports:
            port = ports.find_free_port()
            host = inet('127.0.0.1', port)
            self.add(host)
            with socket.create_connection(('127.0.0.1', port), timeout=10):
                pass
            self.remove(host)
            with self.assertRaises(ConnectionRefusedError):
                socket.create_connection(('127.0.0.1', port), timeout=10)

        self.add_unix(path)
        self.assert_listening_unix(path)
        self.remove(unix(path))
        with self.assertRaises(OSError):
            self.assert_listening_unix(path)

    def test_tcp_and_udp_same_port(self):
        '''Allow a TCP and a UDP rule on the same host port.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()

        with Ports() as ports:
            port = ports.find_free_port()
            host = inet('127.0.0.1', port)
            self.add(host)
            self.add(host, guest_port=53, protocol='udp')
            self.assertEqual(sorted(r['protocol'] for r in self.query()),
                             ['tcp', 'udp'])

            self.remove(host, protocol='udp')
            self.assertEqual([(r['protocol'], r['host'])
                              for r in self.query()], [('tcp', host)])
            with socket.create_connection(('127.0.0.1', port), timeout=10):
                pass

    def test_remove_matching(self):
        '''Remove a rule only by its exact host address and port.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()

        with Ports() as ports:
            port = ports.find_free_port()

            # An empty host means 0.0.0.0, not "any address"
            self.add(inet('127.0.0.1', port))
            with self.assertRaises(QMPError):
                self.remove(inet('', port))
            self.assertEqual(len(self.query()), 1)
            self.remove(inet('127.0.0.1', port))
            self.assertEqual(self.query(), [])

            for addr in ('', '0.0.0.0'):
                self.add(inet('', port))
                self.assertEqual(self.query()[0]['host']['host'], '0.0.0.0')
                self.remove(inet(addr, port))
                self.assertEqual(self.query(), [])

        # A rule with a kernel-assigned port is removed by the assigned port
        self.require_assigned_port()
        added = self.add(inet('127.0.0.1', 0))
        with self.assertRaises(QMPError):
            self.remove(inet('127.0.0.1', 0))
        self.assertEqual(self.query(), [added])
        self.remove(added['host'])
        self.assertEqual(self.query(), [])

    def test_conflict_across_netdevs(self):
        '''Reject a host address already used by another netdev.'''
        self.vm.add_args('-netdev', 'user,id=vnet', '-netdev', 'user,id=vnet2')
        self.vm.launch()
        path = os.path.join(self.socket_dir().name, 'shared.sock')

        with Ports() as ports:
            host = inet('127.0.0.1', ports.find_free_port())
            self.add(host)
            with self.assertRaises(QMPError):
                self.add(host, netdev_id='vnet2')

        self.add_unix(path)
        with self.assertRaisesRegex(QMPError, 'already in use'):
            self.add_unix(path, netdev_id='vnet2')
        self.assertEqual(self.query('vnet2'), [])
        self.assert_listening_unix(path)

    def test_unix_same_socket_via_symlink(self):
        '''Detect the same socket path reached through a symlink.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        real = os.path.join(self.socket_dir().name, 'real')
        link = os.path.join(self.socket_dir().name, 'link')
        os.mkdir(real)
        os.symlink(real, link)

        self.add_unix(os.path.join(real, 's.sock'))
        with self.assertRaisesRegex(QMPError, 'already in use'):
            self.add_unix(os.path.join(link, 's.sock'), guest_port=23)
        self.assertEqual(len(self.query()), 1)
        self.assert_listening_unix(os.path.join(real, 's.sock'))

    def test_netdev_del(self):
        '''Free the host addresses of a deleted netdev.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        path = os.path.join(self.socket_dir().name, 'del.sock')

        with Ports() as ports:
            port = ports.find_free_port()
            self.add(inet('127.0.0.1', port))
            self.add_unix(path, guest_port=23)

            self.vm.cmd('netdev_del', id='vnet')
            with self.assertRaises(QMPError):
                self.query()
            with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
                s.bind(('127.0.0.1', port))

        self.vm.cmd('netdev_add', type='user', id='vnet2')
        self.add_unix(path, netdev_id='vnet2')
        self.assert_listening_unix(path)

    def test_many_assigned_ports(self):
        '''Assign a distinct port to each of many rules.'''
        self.require_assigned_port()
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()

        for guest_port in range(1, 17):
            self.add(inet('127.0.0.1', 0), guest_port=guest_port)
        ports = {int(r['guest']['port']): int(r['host']['port'])
                 for r in self.query()}
        self.assertEqual(set(ports), set(range(1, 17)))
        self.assertEqual(len(set(ports.values())), 16)
        for port in ports.values():
            self.assertGreater(port, 0)
            with socket.create_connection(('127.0.0.1', port), timeout=10):
                pass

    def test_unix_path_too_long(self):
        '''Reject a Unix socket path that does not fit sockaddr_un.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        path = os.path.join(self.socket_dir().name, 'x' * 120)

        with self.assertRaisesRegex(QMPError, 'too long'):
            self.add_unix(path)
        self.assertEqual(self.query(), [])

    def test_bind_failures(self):
        '''Report failures to bind the host address.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()

        # 192.0.2.1 (TEST-NET-1) may still be bindable, e.g. if assigned
        # locally or with net.ipv4.ip_nonlocal_bind=1
        addr = '192.0.2.1'
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
            try:
                s.bind((addr, 0))
                bindable = True
            except OSError:
                bindable = False
        host = inet(addr, 0)
        if bindable:
            self.require_assigned_port()
            added = self.add(host)
            self.assertEqual(added['host']['host'], addr)
            self.remove(added['host'])
        else:
            with self.assertRaisesRegex(QMPError, 'Could not set up'):
                self.add(host)
        self.assertEqual(self.query(), [])

        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.bind(('127.0.0.1', 0))
            port = s.getsockname()[1]
            with self.assertRaisesRegex(QMPError, 'Could not set up'):
                self.add(inet('127.0.0.1', port), guest_port=53,
                         protocol='udp')
        self.assertEqual(self.query(), [])

    def test_ipv6_rejected(self):
        '''Reject IPv6 addresses until they are supported.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()

        # Update once IPv6 host forwarding is supported
        with self.assertRaisesRegex(QMPError, 'Bad host address'):
            self.add(inet('::1', 0))
        with self.assertRaisesRegex(QMPError, 'Unsupported'):
            self.add({**inet('', 0), 'ipv6': True})
        with self.assertRaisesRegex(QMPError, 'Bad guest address'):
            self.add(inet('', 0), guest_addr='::1')
        self.assertEqual(self.query(), [])

    def test_hmp_remove_invalid(self):
        '''Reject malformed rules in the HMP hostfwd_remove.'''
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        self.skipTestIfNoHMP()

        # 'unix' is a bad protocol name without Unix socket support
        for rule, reason in (('tcp', 'No : separators'),
                             ('sctp::22', 'Bad protocol name'),
                             ('tcp:22', 'Missing : separator'),
                             ('tcp:bogus:22', 'Bad host address'),
                             ('tcp::bogus', 'Bad host port'),
                             ('tcp::65536', 'Bad host port'),
                             ('unix:', 'Missing unix socket path|'
                                       'Bad protocol name')):
            self.assertRegex(self.hmp(f'hostfwd_remove vnet {rule}'),
                             rf'^invalid format \(({reason})\)\r\n$', rule)

    def test_cmdline_errors(self):
        '''Fail to start with invalid or conflicting -netdev hostfwd rules.'''
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as busy:
            busy.bind(('127.0.0.1', 0))
            busy.listen()
            port = busy.getsockname()[1]
            cases = [
                ('sctp::0-:22', 'Bad protocol name'),
                ('tcp::bogus-:22', 'Bad host port'),
                ('tcp::0-:0', 'Bad guest port'),
                (f'tcp:127.0.0.1:{port}-:22', 'Could not set up'),
            ]
            for i, (rule, reason) in enumerate(cases):
                vm = self.get_vm(name=f'bad{i}')
                vm.add_args('-netdev', f'user,id=vnet,hostfwd={rule}')
                with self.assertRaises(VMLaunchFailure) as cm:
                    vm.launch()
                self.assertIn(reason, cm.exception.output)


if __name__ == '__main__':
    QemuSystemTest.main()
