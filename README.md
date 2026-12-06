# fs

`fs` is a small filesystem inspector written in C11. Give it a path, or let it
use the current directory, and it reports the filesystem and mount behind that
path, its storage, its ownership, and what the current process can actually do
with it.

It is not a `df` clone. It focuses on the questions that come up when a path
behaves unexpectedly: which mount is this really on, who owns it, what does the
kernel say my process may do, and why.

`fs` does not need root. Everything it reports comes from interfaces an
ordinary process can read, and anything it cannot read is reported as unknown
rather than guessed.

## Features

- **Filesystem:** type, mount point, mount source, mount and superblock options,
  read-only state, and the device identifier.
- **Storage:** total, used, free, and available-to-you space, from `statvfs`.
- **Classification:** whether the mount is backed by a `/dev` block device or is
  virtual or logical (`tmpfs`, `proc`, FUSE, and so on). Partition identity is
  not determined.
- **Ownership:** owner and group, with names where the account databases have
  them, plus the mode bits and whether the current process is the owner or a
  group member.
- **ACLs:** Linux POSIX access ACLs, read from the kernel's xattr interface.
- **Process identity:** real and effective UID and GID, names, and supplementary
  groups.
- **Effective access:** read, write, execute, and directory search, checked by
  the kernel with the effective IDs. Mode bits alone are not used as the answer.
  Traversal of every ancestor directory is checked too.
- **Three views:** a plain sectioned view, a human-readable view, and a centred
  tree.
- **Honest output:** when something cannot be determined, the line says so and
  gives the reason. Optional failures become warnings and do not stop the run.

## Installation

### Termux (Android)

```sh
pkg update
pkg install clang make git
git clone https://github.com/cesarismybeloved/fs.git
cd fs
make CC=clang
make test
make install
```

`make install` uses the `PREFIX` that Termux already sets in its environment
(`/data/data/com.termux/files/usr`), so the binary lands in Termux's `bin`
directory. No root is required.

> **Note:** the Termux path above is the intended procedure. It has not yet been
> run on a physical Android device. See [Compatibility](#compatibility).

### Linux

```sh
git clone https://github.com/cesarismybeloved/fs.git
cd fs
make
make test
sudo make install            # installs to /usr/local/bin/fs
```

Or install without root into your own prefix:

```sh
make install PREFIX="$HOME/.local"
```

## Building

Requirements: a C11 compiler (GCC or Clang), GNU Make, and a POSIX-like C
library. There are no other dependencies.

| Command | Result |
| --- | --- |
| `make` | builds `build/fs` |
| `make test` | builds and runs `build/test_fs` |
| `make CC=clang` | uses Clang instead of the default `cc` |
| `make SANITIZE=1 test` | adds AddressSanitizer and UBSan |
| `make install` | installs to `$(PREFIX)/bin/fs` |
| `make clean` | removes `build/` |

## Usage

```
fs [flags] [path]
```

If `path` is omitted, `fs` inspects the current directory.

### Flags

| Flag | Meaning |
| --- | --- |
| `-h`, `--human` | Human-readable sizes, permission descriptions, and names |
| `-t`, `-tree`, `--tree` | Centred tree view |
| `-u`, `--users` | Only user-related information |
| `-g`, `--groups` | Only group-related information |
| `-perms`, `--perms` | Only the current process's effective access |
| `--github` | Show the repository banner |
| `--help` | Show usage |

`-h` means human-readable output, not help. Views combine: `-u -g` shows both
user and group information. Short flags are not clustered, so write `-h -t`
rather than `-ht`.

### Examples

Full report for a directory:

```sh
fs ~
```

Human-readable report for a file on external storage:

```sh
fs -h ~/storage/downloads/report.pdf
```

Only what the current process can do with a path:

```sh
fs -perms /etc/hosts
```

Centred tree view:

```sh
fs -t .
```

## Output

Plain view (`fs -u /etc/hosts`, abridged):

```
Ownership
  Owner                    0
  Owner name               root
  Owner relation           current process is not the owner

Process
  Real uid                 1000
  Username                 shell
  Effective uid            1000
  Superuser                no
```

Human view of permissions (`fs -h -perms /etc/shadow`, run as an ordinary user):

```
Access
  Path                     /etc/shadow
  Mode-bit class           other
  Metadata grants          read no, write no, execute no
  Read                     denied
  Write                    denied
  Traversal (ancestors)    allowed
```

Tree view:

```
                                 /home/user/project
                                        |
                                    Filesystem
                                        |
                                Requested path: .
                         Resolved path: /home/user/project
                              Filesystem type: ext4
                                        |
                                    Access
                                        |
                              Mode-bit class: owner
                                  Read: allowed
                                        |
```

Set `NO_COLOR=1` for plain text, or pipe the output: colour is written only when
standard output is a terminal, and `TERM=dumb` also turns it off.

## Colour

Colour is controlled in one place, `src/colors.c`. It is enabled only when:

- standard output is a terminal,
- `NO_COLOR` is unset or empty, and
- `TERM` is set and is not `dumb`.

## Compatibility

Testado e compilado em hardware real:

| Plataforma | Arquitetura | Resultado |
| --- | --- | --- |
| Linux | aarch64 (ARM 64 bits) | Compilado e testes passando (36 testes, 161 verificações) |
| Termux (Android) | Aparelho Android com Termux | `fs` executado com sucesso em `/data` (f2fs) e `/system/bin` (erofs) |

Integração contínua (GitHub Actions) compila e testa em:

| Arquitetura | Ambiente | Compiladores |
| --- | --- | --- |
| x86_64 | Nativo (Ubuntu) | GCC, Clang |
| x86_32 | Host de 64 bits, compilado com `-m32` | GCC, Clang |
| armv7 (ARM 32 bits) | Emulado com QEMU (container Ubuntu 22.04) | GCC, Clang |
| aarch64 (ARM 64 bits) | Emulado com QEMU (container Ubuntu 22.04) | GCC, Clang |

Os resultados emulados mostram que o código está correto para esses conjuntos de
instruções e layouts de biblioteca C. Eles não substituem a execução em hardware
real.

| Plataforma | Status |
| --- | --- |
| Linux (glibc) | Coberto pela matriz de CI e testado em aarch64 |
| Termux (Android) | Alvo principal. Testado em aparelho real; a cobertura de testes automatizados no Android ainda é manual |
| Outros sistemas UNIX-like (BSD, macOS) | Não testado nem suportado. O código depende de interfaces do Linux, como `/proc/self/mountinfo` e `sys/statvfs.h` |

As partes específicas do Linux são protegidas em tempo de compilação: o caminho
de ACL via xattr só é compilado onde `__linux__` está definido (Linux e Android),
e `ST_RDONLY` só é usado quando o cabeçalho o define. As informações de montagem
vêm de `/proc/self/mountinfo` e são reportadas como indisponíveis se esse arquivo
não puder ser lido.

Arquivos maiores que 4 GB são tratados em sistemas de 32 bits, porque o build
define `_FILE_OFFSET_BITS=64`.

## Known limitations

- **Physical partitions are not determined.** `fs` reports whether a mount source
  is a `/dev` node, but does not map it to a disk or partition.
- **Android restricts what can be seen.** Mount entries and some device nodes
  may be missing or hidden from an app process. Where `fs` cannot see something,
  it says so.
- **Names depend on the account database.** Android app UIDs often have no
  passwd entry, so they appear as numbers marked unresolved. `fs` does not invent
  names.
- **Not every user who can reach a path is listed.** The operating system does
  not expose that set to an ordinary process, so `fs` reports the owner, the
  owning group, the ACL entries it can read, and the current process's own
  access.
- **ACLs are read only on Linux.** Other platforms report ACL inspection as
  unsupported.
- **Access results for root are not representative.** Root bypasses ordinary
  permission checks, and `fs` says so.
- **Storage numbers are what the kernel reports.** Filesystems that do not
  implement `statvfs` meaningfully show as unknown.
- **Sizes use powers of 1024** and are labelled `KB`, `MB`, and so on.
- **Long values wrap** in tree view, so very deep paths produce several lines.

## License

`fs` is released under the MIT License. See [LICENSE](LICENSE).

## Reporting issues

Ideas and bugs: <https://github.com/cesarismybeloved/fs>

Security issues: see [SECURITY.md](SECURITY.md).
