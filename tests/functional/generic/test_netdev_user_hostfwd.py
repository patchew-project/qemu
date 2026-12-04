#!/usr/bin/env python3
#
# Test the user mode network host forwarding QMP commands
#
# SPDX-License-Identifier: GPL-2.0-or-later

import json
import os
import socket

from qemu.machine.machine import VMLaunchFailure
from qemu.qmp import QMPError

from qemu_test import QemuSystemTest
from qemu_test.config import BUILD_DIR
from qemu_test.ports import Ports


class NetdevUserHostFwd(QemuSystemTest):

    def setUp(self):
        super().setUp()
        self.require_netdev('user')
        self.set_machine('none')

    def query(self, netdev_id='vnet'):
        res = self.vm.cmd('query-netdev-user-hostfwd', id=netdev_id)
        self.assertEqual(len(res), 1)
        self.assertEqual(res[0]['id'], netdev_id)
        return res[0]['hostfwd']

    def query_assigned(self):
        with (BUILD_DIR / 'meson-info/intro-dependencies.json').open() as deps:
            version = next(dep['version'] for dep in json.load(deps)
                           if dep['name'] == 'slirp')
        try:
            return self.query()
        except QMPError as err:
            if tuple(map(int, version.split('.')[:2])) >= (4, 9):
                raise
            self.assertIn('Could not determine the assigned host port',
                          str(err))
            return None

    def hmp(self, command_line):
        return self.vm.cmd('human-monitor-command', command_line=command_line)

    def add(self, host, guest_port=22, netdev_id='vnet'):
        self.vm.cmd('netdev-user-hostfwd-add', id=netdev_id,
                    hostfwd={'host': host, 'guest-port': guest_port})

    def remove(self, host, netdev_id='vnet'):
        self.vm.cmd('netdev-user-hostfwd-remove', id=netdev_id, host=host)

    def add_unix(self, path, guest_port=22, netdev_id='vnet'):
        try:
            self.add({'protocol': 'unix', 'path': path}, guest_port,
                     netdev_id)
        except QMPError as e:
            if 'not supported' in str(e):
                self.skipTest('no Unix socket host forwarding support')
            raise

    def assert_listening_unix(self, path):
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.settimeout(10)
            s.connect(path)

    def test_cmdline(self):
        self.vm.add_args('-netdev',
                         'user,id=vnet,hostfwd=tcp:127.0.0.1:0-:22,'
                         'hostfwd=udp::0-10.0.2.15:53')
        self.vm.launch()

        assigned = self.query_assigned()
        if assigned is None:
            return
        rules = {r['host']['protocol']: r for r in assigned}
        self.assertEqual(set(rules), {'tcp', 'udp'})

        tcp = rules['tcp']
        self.assertEqual(tcp['host']['addr'], '127.0.0.1')
        self.assertGreater(tcp['host']['port'], 0)
        self.assertNotIn('guest-addr', tcp)
        self.assertEqual(tcp['guest-port'], 22)

        udp = rules['udp']
        self.assertEqual(udp['host']['addr'], '0.0.0.0')
        self.assertGreater(udp['host']['port'], 0)
        self.assertEqual(udp['guest-addr'], '10.0.2.15')
        self.assertEqual(udp['guest-port'], 53)

        # The reported port is the one QEMU is listening on
        with socket.create_connection(('127.0.0.1', tcp['host']['port']),
                                      timeout=10):
            pass

    def test_add_remove(self):
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        self.assertEqual(self.query(), [])

        with Ports() as ports:
            port = ports.find_free_port()
            host = {'protocol': 'tcp', 'addr': '127.0.0.1', 'port': port}
            self.vm.cmd('netdev-user-hostfwd-add', id='vnet',
                        hostfwd={'host': host, 'guest-port': 22})
        rules = self.query()
        self.assertEqual(len(rules), 1)
        self.assertEqual(rules[0]['host'], host)
        self.assertEqual(rules[0]['guest-port'], 22)

        # The host port is taken now
        with self.assertRaises(QMPError):
            self.vm.cmd('netdev-user-hostfwd-add', id='vnet',
                        hostfwd={'host': host, 'guest-port': 23})
        self.assertEqual(len(self.query()), 1)

        self.vm.cmd('netdev-user-hostfwd-remove', id='vnet', host=host)
        self.assertEqual(self.query(), [])
        with self.assertRaises(QMPError):
            self.vm.cmd('netdev-user-hostfwd-remove', id='vnet', host=host)

        # The port is free again
        self.vm.cmd('netdev-user-hostfwd-add', id='vnet',
                    hostfwd={'host': host, 'guest-port': 23})
        self.assertEqual(self.query()[0]['host']['port'], port)

    def test_read_back_with_existing_rules(self):
        self.vm.add_args('-netdev', 'user,id=vnet,hostfwd=tcp:127.0.0.1:0-:22')
        self.vm.launch()
        assigned = self.query_assigned()
        if assigned is None:
            self.skipTest('multi-rule read-back needs listener registration')
        first = assigned[0]['host']['port']

        self.vm.cmd('netdev-user-hostfwd-add', id='vnet',
                    hostfwd={'host': {'protocol': 'tcp', 'addr': '127.0.0.1',
                                      'port': 0},
                             'guest-port': 80})
        rules = {r['guest-port']: r['host'] for r in self.query()}
        self.assertEqual(set(rules), {22, 80})
        self.assertEqual(rules[22]['port'], first)
        self.assertGreater(rules[80]['port'], 0)
        self.assertNotEqual(rules[80]['port'], first)
        for host in rules.values():
            with socket.create_connection(('127.0.0.1', host['port']),
                                          timeout=10):
                pass

    def test_udp_add_remove(self):
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()

        self.vm.cmd('netdev-user-hostfwd-add', id='vnet',
                    hostfwd={'host': {'protocol': 'udp', 'port': 0},
                             'guest-port': 53})
        rules = self.query_assigned()
        if rules is None:
            return
        self.assertEqual(len(rules), 1)
        host = rules[0]['host']
        self.assertEqual(host['protocol'], 'udp')
        self.assertEqual(host['addr'], '0.0.0.0')
        self.assertGreater(host['port'], 0)

        self.vm.cmd('netdev-user-hostfwd-remove', id='vnet', host=host)
        self.assertEqual(self.query(), [])

    def test_query_all(self):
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
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        path = os.path.join(self.socket_dir().name, 'fwd.sock')

        self.add_unix(path)
        rules = self.query()
        self.assertEqual(len(rules), 1)
        self.assertEqual(rules[0]['host'], {'protocol': 'unix', 'path': path})
        self.assertEqual(rules[0]['guest-port'], 22)
        self.assert_listening_unix(path)

        # A path used by another rule is rejected and left alone
        with self.assertRaises(QMPError):
            self.add_unix(path, guest_port=23)
        self.assertEqual(len(self.query()), 1)
        self.assert_listening_unix(path)

        self.vm.cmd('netdev-user-hostfwd-remove', id='vnet',
                    host={'protocol': 'unix', 'path': path})
        self.assertEqual(self.query(), [])
        with self.assertRaises(QMPError):
            self.vm.cmd('netdev-user-hostfwd-remove', id='vnet',
                        host={'protocol': 'unix', 'path': path})

        # A leftover socket file can be reused
        self.add_unix(path)
        self.assert_listening_unix(path)

    def test_unix_stale_socket(self):
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        path = os.path.join(self.socket_dir().name, 'stale.sock')
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.bind(path)

        self.add_unix(path)
        self.assertEqual(len(self.query()), 1)
        self.assert_listening_unix(path)

    def test_unix_not_a_socket(self):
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
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        self.skipTestIfNoHMP()

        with Ports() as ports:
            port = ports.find_free_port()
            rule = f'tcp:127.0.0.1:{port}'
            self.assertEqual(self.hmp(f'hostfwd_add vnet {rule}-:22'), '')
        self.assertEqual(self.query()[0]['host']['port'], port)
        self.assertEqual(self.hmp(f'hostfwd_remove vnet {rule}'),
                         f'host forwarding rule for {rule} removed\r\n')
        self.assertEqual(self.hmp(f'hostfwd_remove vnet {rule}'),
                         f'host forwarding rule for {rule} not found\r\n')

        self.assertIn('Bad host port', self.hmp('hostfwd_add vnet tcp::-:22'))
        self.assertEqual(self.query(), [])

    def test_hmp_unix(self):
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        self.skipTestIfNoHMP()
        path = os.path.join(self.socket_dir().name, 'hmp.sock')
        self.add_unix(path)

        self.assertEqual(self.hmp(f'hostfwd_remove vnet unix:{path}'),
                         f'host forwarding rule for unix:{path} removed\r\n')
        self.assertEqual(self.query(), [])

    def test_errors(self):
        self.vm.add_args('-netdev', 'user,id=vnet',
                         '-netdev', 'socket,id=sock,listen=127.0.0.1:0')
        self.vm.launch()
        hostfwd = {'host': {'protocol': 'tcp', 'port': 0}, 'guest-port': 22}

        for netdev_id in ('nonexistent', 'sock'):
            with self.assertRaises(QMPError):
                self.vm.cmd('netdev-user-hostfwd-add', id=netdev_id,
                            hostfwd=hostfwd)
            with self.assertRaises(QMPError):
                self.vm.cmd('query-netdev-user-hostfwd', id=netdev_id)

        bad = [
            {'host': {'protocol': 'tcp', 'addr': 'bogus', 'port': 0},
             'guest-port': 22},
            {'host': {'protocol': 'tcp', 'port': 0}, 'guest-addr': 'bogus',
             'guest-port': 22},
            {'host': {'protocol': 'tcp', 'port': 0}, 'guest-port': 0},
            {'host': {'protocol': 'unix', 'path': 'relative'},
             'guest-port': 22},
        ]
        for hostfwd in bad:
            with self.assertRaises(QMPError):
                self.vm.cmd('netdev-user-hostfwd-add', id='vnet',
                            hostfwd=hostfwd)
        self.assertEqual(self.query(), [])

    def test_remove_stops_listening(self):
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        path = os.path.join(self.socket_dir().name, 'gone.sock')

        with Ports() as ports:
            port = ports.find_free_port()
            host = {'protocol': 'tcp', 'addr': '127.0.0.1', 'port': port}
            self.add(host)
            with socket.create_connection(('127.0.0.1', port), timeout=10):
                pass
            self.remove(host)
            with self.assertRaises(ConnectionRefusedError):
                socket.create_connection(('127.0.0.1', port), timeout=10)

        self.add_unix(path)
        self.assert_listening_unix(path)
        self.remove({'protocol': 'unix', 'path': path})
        with self.assertRaises(OSError):
            self.assert_listening_unix(path)

    def test_tcp_and_udp_same_port(self):
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()

        with Ports() as ports:
            port = ports.find_free_port()
            tcp = {'protocol': 'tcp', 'addr': '127.0.0.1', 'port': port}
            udp = {'protocol': 'udp', 'addr': '127.0.0.1', 'port': port}
            self.add(tcp)
            self.add(udp, guest_port=53)
            self.assertEqual(sorted(r['host']['protocol']
                                    for r in self.query()), ['tcp', 'udp'])

            self.remove(udp)
            self.assertEqual([r['host'] for r in self.query()], [tcp])
            with socket.create_connection(('127.0.0.1', port), timeout=10):
                pass

    def test_remove_matching(self):
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()

        with Ports() as ports:
            port = ports.find_free_port()

            # Omitting addr means 0.0.0.0, not "any address"
            self.add({'protocol': 'tcp', 'addr': '127.0.0.1', 'port': port})
            with self.assertRaises(QMPError):
                self.remove({'protocol': 'tcp', 'port': port})
            self.assertEqual(len(self.query()), 1)
            self.remove({'protocol': 'tcp', 'addr': '127.0.0.1',
                         'port': port})
            self.assertEqual(self.query(), [])

            for addr in ({}, {'addr': '0.0.0.0'}):
                self.add({'protocol': 'tcp', 'port': port})
                self.assertEqual(self.query()[0]['host']['addr'], '0.0.0.0')
                self.remove({'protocol': 'tcp', 'port': port, **addr})
                self.assertEqual(self.query(), [])

        # A rule with a kernel-assigned port is removed by the assigned port
        self.add({'protocol': 'tcp', 'addr': '127.0.0.1', 'port': 0})
        with self.assertRaises(QMPError):
            self.remove({'protocol': 'tcp', 'addr': '127.0.0.1', 'port': 0})
        rules = self.query_assigned()
        if rules is None:
            return
        self.assertEqual(len(rules), 1)
        self.remove(rules[0]['host'])
        self.assertEqual(self.query(), [])

    def test_conflict_across_netdevs(self):
        self.vm.add_args('-netdev', 'user,id=vnet', '-netdev', 'user,id=vnet2')
        self.vm.launch()
        path = os.path.join(self.socket_dir().name, 'shared.sock')

        with Ports() as ports:
            host = {'protocol': 'tcp', 'addr': '127.0.0.1',
                    'port': ports.find_free_port()}
            self.add(host)
            with self.assertRaises(QMPError):
                self.add(host, netdev_id='vnet2')

        self.add_unix(path)
        with self.assertRaisesRegex(QMPError, 'already in use'):
            self.add_unix(path, netdev_id='vnet2')
        self.assertEqual(self.query('vnet2'), [])
        self.assert_listening_unix(path)

    def test_unix_same_socket_via_symlink(self):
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
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        path = os.path.join(self.socket_dir().name, 'del.sock')

        with Ports() as ports:
            port = ports.find_free_port()
            self.add({'protocol': 'tcp', 'addr': '127.0.0.1', 'port': port})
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
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()

        for guest_port in range(1, 17):
            self.add({'protocol': 'tcp', 'addr': '127.0.0.1', 'port': 0},
                     guest_port=guest_port)
        rules = self.query_assigned()
        if rules is None:
            return
        ports = {r['guest-port']: r['host']['port'] for r in rules}
        self.assertEqual(set(ports), set(range(1, 17)))
        self.assertEqual(len(set(ports.values())), 16)
        for port in ports.values():
            self.assertGreater(port, 0)
            with socket.create_connection(('127.0.0.1', port), timeout=10):
                pass

    def test_unix_path_too_long(self):
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        path = os.path.join(self.socket_dir().name, 'x' * 120)

        with self.assertRaisesRegex(QMPError, 'too long'):
            self.add_unix(path)
        self.assertEqual(self.query(), [])

    def test_bind_failures(self):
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
        host = {'protocol': 'tcp', 'addr': addr, 'port': 0}
        if bindable:
            self.add(host)
            rules = self.query_assigned()
            if rules is not None:
                self.assertEqual(rules[0]['host']['addr'], addr)
                self.remove(rules[0]['host'])
        else:
            with self.assertRaisesRegex(QMPError, 'Could not set up'):
                self.add(host)
        self.assertEqual(self.query(), [])

        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.bind(('127.0.0.1', 0))
            port = s.getsockname()[1]
            with self.assertRaisesRegex(QMPError, 'Could not set up'):
                self.add({'protocol': 'udp', 'addr': '127.0.0.1',
                          'port': port}, guest_port=53)
        self.assertEqual(self.query(), [])

    def test_ipv6_rejected(self):
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()

        # Update once IPv6 host forwarding is supported
        with self.assertRaisesRegex(QMPError, 'Bad host address'):
            self.add({'protocol': 'tcp', 'addr': '::1', 'port': 0})
        with self.assertRaisesRegex(QMPError, 'Bad guest address'):
            self.vm.cmd('netdev-user-hostfwd-add', id='vnet',
                        hostfwd={'host': {'protocol': 'tcp', 'port': 0},
                                 'guest-addr': '::1', 'guest-port': 22})
        self.assertEqual(self.query(), [])

    def test_hmp_remove_invalid(self):
        self.vm.add_args('-netdev', 'user,id=vnet')
        self.vm.launch()
        self.skipTestIfNoHMP()

        for rule in ('sctp::22', 'tcp:bogus:22', 'tcp::bogus', 'tcp::65536',
                     'unix:relative'):
            self.assertEqual(self.hmp(f'hostfwd_remove vnet {rule}'),
                             'invalid format\r\n', rule)

    def test_cmdline_errors(self):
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
