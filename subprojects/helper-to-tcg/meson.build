##
##  Copyright(c) 2026 rev.ng Labs Srl. All Rights Reserved.
##
##  This program is free software; you can redistribute it and/or modify
##  it under the terms of the GNU General Public License as published by
##  the Free Software Foundation; either version 2 of the License, or
##  (at your option) any later version.
##
##  This program is distributed in the hope that it will be useful,
##  but WITHOUT ANY WARRANTY; without even the implied warranty of
##  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
##  GNU General Public License for more details.
##
##  You should have received a copy of the GNU General Public License
##  along with this program; if not, see <http://www.gnu.org/licenses/>.
##

project('helper-to-tcg', ['cpp'], version: '0.8')

python = import('python').find_installation()

# Find LLVM using llvm-config manually.  Needed as meson struggles when multiple
# versions of LLVM are installed on the same system (always returns the most
# recent).
llvm_config = get_option('llvm_config_path')
cpp_args = run_command(llvm_config, '--cxxflags', check: true).stdout().strip().split()
bindir = run_command(llvm_config, '--bindir', check: true).stdout().strip()
ldflags = run_command(llvm_config, '--ldflags', check: true).stdout().strip().split()
libs = run_command(llvm_config, '--libs', check: true).stdout().strip().split()
syslibs = run_command(llvm_config, '--system-libs', check: true).stdout().strip().split()
incdir = run_command(llvm_config, '--includedir', check: true).stdout().strip().split()
version = run_command(llvm_config, '--version', check: true).stdout().strip()
version_major = version.split('.')[0].to_int()

# Check LLVM version manually
if version_major < 18 or version_major > 23
    error('LLVM version', version, 'not supported.')
endif

sources = [
    'src/LlvmCompat.cpp',
    'src/Pipeline.cpp',
    'src/MapAnnotationAnalysis.cpp',
    'src/MapDebugInfoAnalysis.cpp',
    'src/MapTcgGlobalAnalysis.cpp',
    'src/PrepareForOptPass/PrepareForOptPass.cpp',
    'src/PseudoInst.cpp',
    'src/PrepareForTcgPass/PrepareForTcgPass.cpp',
    'src/PrepareForTcgPass/TransformGEPs.cpp',
    'src/PrepareForTcgPass/TcgInstructionSelection.cpp',
    'src/PrepareForTcgPass/IdentityMap.cpp',
    'src/TcgGenPass/TcgGenPass.cpp',
    'src/TcgGenPass/TcgEmit.cpp',
    'src/TcgGenPass/LinearizeBlocks.cpp',
    'src/TcgGenPass/MapArguments.cpp',
    'src/TcgGenPass/MapConstantExpressions.cpp',
    'src/TcgGenPass/MapTemporaries.cpp',
    'src/TcgGenPass/MapTcgOperations.cpp',
]

clang = bindir / 'clang'
llvm_link = bindir / 'llvm-link'

get_llvm_ir_cmd = [python, meson.current_source_dir() / 'get-llvm-ir.py',
                   '--compile-commands', 'compile_commands.json',
                   '--clang', clang,
                   '--llvm-link', llvm_link]

pipeline = executable('helper-to-tcg', sources,
                      include_directories: ['include'] + [incdir],
                      link_args: [ldflags] + [libs] + [syslibs],
                      cpp_args: cpp_args)

subdir('tests')
