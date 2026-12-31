### Tools Version List

+ Make: GNU Make 4.4.1
+ Qemu: 9.1.91
+ MSVC: VS2026
+ x86_64-elf-gcc: gcc version 13.2.0 (GCC)
+ x86_64-elf-ld: GNU ld (GNU Binutils) 2.41
+ x86_64-elf-objcopy: GNU objcopy (GNU Binutils) 2.41

## 运行前的准备工作

### 1. 工具清单

| 用途 | 工具 | 说明 |
| --- | --- | --- |
| 内核/用户程序构建 | Cygwin64（make、gdb） | `C:\cygwin64\bin` 已在 PATH 中即可 |
| 内核/用户程序构建 | x86_64-elf-gcc 13.2.0 + Binutils 2.41 | 预编译包 `x86_64-elf-tools-windows.zip`（lordmilko/i686-elf-tools 的 13.2.0 发布），解压后把 `bin` 加入 PATH，本机放在 `D:\devtools\x86_64-elf` |
| 虚拟机 | QEMU（`qemu-system-x86_64`） | 加入 PATH |
| UEFI 构建 | Visual Studio 2026 生成工具（含 VCTools 工作负载，提供 cl/nmake） | 工具链标签为 `VS2026` |
| UEFI 构建 | Python 3.12（`py -3` 启动器可用） | EDK2 的 BaseTools 依赖 |
| UEFI 构建 | NASM | EDK2 汇编文件依赖 |
| UEFI 构建 | ACPICA iasl | OVMF 的 ACPI 表编译依赖 |
| 磁盘镜像 | Node.js + `csfs` | `npm install -g csos-fsshell`（或本地 `npm link`），提供 `csfs` 命令 |

### 2. 环境变量

| 变量 | 示例 | 用途 |
| --- | --- | --- |
| `NASM_PREFIX` | `%LOCALAPPDATA%\bin\NASM\` | EDK2 定位 nasm（注意结尾反斜杠） |
| `IASL_PREFIX` | `D:\devtools\iasl\` | EDK2 定位 iasl.exe（注意结尾反斜杠） |
| `VS2026_PREFIX` | 由 `edksetup` 自动设置 | VS 不装在默认路径时见下方补丁说明 |

交叉编译器的 `bin`、QEMU、Python、NASM、iasl 所在目录都应进入 PATH（系统或用户级均可；已打开的终端不会自动刷新，改完要新开窗口）。

### 3. 补齐 EDK2 源码（首次克隆后必做）

仓库只跟踪 `edk2/CsosBootPkg` 与 `edk2/MdeModulePkg/Application/HelloWorld`，其余 EDK2 代码被 `.gitignore` 忽略，需要自行补齐：

1. 完整克隆一份 `tianocore/edk2`，并初始化子模块：`git submodule update --init`。本项目实际用到的子模块包括 openssl、mbedtls、两处 brotli、oniguruma、libfdt、mipisyst、libtl、jansson、libspdm、TPM；
2. 把该源码树（不含 `.git`、上游 HelloWorld）覆盖到本仓库的 `edk2\` 目录；
3. 两处本地补丁（EDK2 属于第三方代码、已被 git 忽略，重新覆盖源码后需重打）：
   - `edk2\BaseTools\set_vsprefix_envs.bat`：VS2026 分支的两处 vswhere 查询需加上 `-products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64`，否则 VS2026 装在非默认路径（如 D 盘）时 `edksetup` 找不到它；
   - `edk2\BaseTools\Conf\tools_def.template` 与 `edk2\Conf\tools_def.txt`：VS2026 的 6 条 `*_CC_FLAGS`（IA32/X64 × DEBUG/RELEASE/NOOPT）末尾加 `/wd4819`。中文代码页（936）下部分上游源文件会触发 C4819，又因 `/WX` 被当作错误，不加必挂。

### 4. 构建

#### 4.1 内核构建（Cygwin bash 或任意能调到 make 的终端）

```bash
make            # 仅编译内核，产物：build/kernel.elf
make kernel     # 同上
make clean      # 清理 build/
```

#### 4.2 用户程序与 OS 安装

用户程序编译与系统文件安装都在统一 `Makefile` 中，通过独立目标完成：

```bash
make install            # 重建并安装全部应用/字体/TinyCC/OpenSSH/Redis 服务，并安装 sysroot 与启动盘文件
make install ls         # 只重建并安装一个应用（也支持 make install APP=ls）
make install tinycc     # 只构建并安装 TinyCC
make install cpm        # 构建并安装 cpm 包管理器（默认使用 OSS 源）
make package-sqlite3    # 构建 SQLite 并把 ELF 发布到 packages/ 包仓库
make package-binutils   # 把 build/toolchain 中的 as/ld/ar/nm 发布为 binutils 包
make package-gcc        # 把 build/toolchain/gcc-deploy 中的自举 GCC 发布为 gcc 包
make install-sysroot    # 只安装标准头文件与 crt0.o/libc.a 到 /usr/{include,lib}
make redis-server       # 构建 Redis 7.2.17 服务端 build/redis-server.elf
make redis-cli          # 构建 Redis 7.2.17 客户端 build/redis-cli.elf
make package-redis      # 把 redis-server 与 redis-cli 发布为 redis 包
make libcrypto          # 构建 OpenSSL 3.5.9 libcrypto 静态库 build/lib/libcrypto.a
make package-openssl    # 把 libcrypto.a 与 OpenSSL 头文件发布为 openssl 包
make openssh            # 构建 OpenSSH 10.6p2 服务端与客户端（sshd/sshd-session/sshd-auth/ssh-keygen/ssh/scp）
make install-openssh    # 安装 OpenSSH 服务端/客户端、默认配置、主机密钥与 /var/empty 到根盘
make package-openssh    # 把 OpenSSH 服务端/客户端与默认配置发布为 openssh 包
make iso                # 生成可 UEFI 启动的 CSOS 系统镜像 build/csos.iso
```

`make install` 会把所需文件拷贝到两个位置：

- `qemu/DEXT4.img` 第 1 分区（ext4 根文件系统）：`/sbin/init`、`/sbin/compositor`、`/bin/terminal`、`/bin/explorer`、`/bin/settings`?`/bin/notepad`、`/bin/sh`、`/bin/ls` 等命令、用户管理命令（`id`/`whoami`/`groups`/`su`/`passwd`/`useradd`/`userdel`/`groupadd`/`groupdel`/`usermod`）、`/etc/passwd`/`/etc/group`/`/etc/shadow`、`/root` 与 `/home/csos`、`/fonts/*`，OpenSSH 服务端与主机密钥、Redis 服务端/客户端、`/etc/services/*.service` 单元、`/var/log` 等目录，以及 sysroot `/usr/include`、`/usr/lib`；
- `qemu/hda-contents`（UEFI 启动的 FAT 盘）：`OVMF.fd`、`EFI/BOOT/BOOTX64.EFI`、`kernel.elf` 以及各用户程序 ELF。

默认安装会启用 `sshd` 与 `redis` 两个服务单元（`[Install] Enabled=yes`），系统启动时由 `init` 的服务管理器自动拉起。

TinyCC 源码位于 `third_party/tinycc`，`make install tinycc` 会交叉构建并安装：

- `/bin/tcc`
- `/usr/lib/tcc/libtcc1.a`
- `/usr/lib/tcc/include`
- `/usr/lib/libtcc.a`
- `/usr/include/libtcc.h`

SQLite（3.55.0 amalgamation）源码位于 `third_party/sqlite`，原样编译官方 `sqlite3.c` 与 `shell.c`，复用 SQLite 内置的 unix VFS（单线程、无 WAL/mmap/扩展），不新增 VFS 源文件。所需 POSIX 接口由 libc 补齐（`ulib.c` 中的 `fchown/utimes/utime/ioctl/gethostname/getpwuid/getrusage/popen/pclose` 及 `fcntl` 记录锁桩，`fcntl.h` 的 `struct flock`，以及 `pwd.h`、`utime.h`、`sys/ioctl.h`、`sys/resource.h`）。sysroot 额外包含 `/usr/include/sqlite3.h` 与 `/usr/lib/libsqlite3.a`。

软件包发布由 `tools/mkpkg.sh` 生成，`make package-*` 会先在本地 `packages/` 目录生成包文件（`tools/mkpkg.sh` 支持单文件和目录树两种格式），再通过 `tools/upload-packages-oss.ps1` 上传到 OSS 仓库 `oss://csos-v2/csos/packages`。本地 `packages/` 只是构建暂存目录，上传后可以删除。

- `make package-sqlite3`：发布单文件包 `sqlite3`（`packages/sqlite3/3.55.0/sqlite3.elf` → `/bin/sqlite3`）；
- `make package-binutils`：把已构建的 `build/toolchain/binutils-build` 产物打包为 `binutils`（`/usr/bin/{ar,nm,as,ld}`）；
- `make package-gcc`：把已构建的 `build/toolchain/gcc-deploy/usr` 中的 `gcc/cpp/cc1/collect2/lto-wrapper/libgcc/crtbegin/crtend` 与 GCC 内部头文件打包为 `gcc`（安装到 `/usr/bin`、`/usr/libexec/gcc/...`、`/usr/lib/gcc/...`，并包含 `/usr/bin/cc` 可执行副本）；
- `make package-libjpeg-turbo`：把 libjpeg-turbo 3.2.2 的头文件和静态库打包为 `libjpeg-turbo`（安装到 `/usr/include`、`/usr/lib/libjpeg.a`）；
- `make package-zlib`：把 zlib 1.3.2 的头文件和静态库打包为 `zlib`（安装到 `/usr/include`、`/usr/lib/libz.a`）；
- `make package-libpng`：把 libpng 1.6.59 的头文件和静态库打包为 `libpng`（安装到 `/usr/include`、`/usr/lib/libpng.a`，运行时/链接时需要同时安装 `zlib` 包）；
- `make package-openssh`：把 OpenSSH 10.6p2 服务端/客户端 `sshd`/`sshd-session`/`sshd-auth`/`ssh-keygen`/`ssh`/`scp`、默认 `sshd_config` 以及 `/var/empty`、`/var/run` 目录打包为 `openssh`（不包含主机密钥）。

Redis 7.2.17 源码位于 `third_party/redis`，CSOS 兼容层位于 `third_party/redis/csos`（最小 pthread 无操作桩、`epoll` 到 `poll` 的适配、`poll`/`select`/`iovec`/`inet_*`/`termios`/`glob`/`dlfcn` 等补齐，以及 Redis 单线程静态构建配置）。为适配 CSOS，Redis 服务端默认只监听 IPv4 `0.0.0.0:6379` 并关闭 `protected-mode`，可直接运行：

```sh
redis-server                              # 默认前台运行，监听 0.0.0.0:6379
redis-server --bind 0.0.0.0 --port 6379   # 也可显式指定参数或传入 redis.conf
redis-cli -h <redis-host> -p 6379 PING    # 客户端连接测试
```

当前移植为单线程版本，未启用 TLS；线程桩不创建后台线程，持久化/AOF 建议通过配置按需开启。`make package-redis` 会发布目录包 `redis`（`/bin/redis-server`、`/bin/redis-cli`）。

OpenSSL 3.5.9 源码位于 `third_party/openssl`，CSOS 兼容配置位于 `third_party/openssl/csos`。当前仅交叉构建静态 `libcrypto.a`（`no-shared no-dso no-threads no-asm no-apps no-tests no-legacy` 等裁剪配置），不构建 `libssl.a` 和命令行 `openssl`；内核新增 `/dev/random`、`/dev/urandom` 字符设备供 OpenSSL 熵源使用。`make package-openssl` 发布目录包 `openssl`（`/usr/include/openssl/*.h`、`/usr/lib/libcrypto.a`），可由 OpenSSH 等程序以 `-lcrypto` 静态链接。

OpenSSH 10.6p2 源码位于 `third_party/openssh`，通过 `tools/configure-openssh.sh` 在 `build/openssh` 外部构建，静态链接 OpenSSL 3.5.9 `libcrypto.a`；当前构建服务端与客户端组件 `sshd`、`sshd-session`、`sshd-auth`、`ssh-keygen`、`ssh`、`scp`，保留标准 privilege separation（privsep 用户 `sshd`、chroot 目录 `/var/empty`），关闭 zlib/PAM/SELinux/audit/libedit/ldns/pkcs11/security-key/lastlog/utmp/wtmp/shadow 等非必需特性。对应内核/用户态基础设施包括 AF_UNIX 流式套接字与 `SCM_RIGHTS`、任务凭证与 `chroot`、`/etc/passwd` 与 `/etc/group` NSS、VFS 权限/属主/umask、`poll`/`select`/`ppoll` 等待、`getifaddrs`/`freeifaddrs`、IPv4 TCP 与 POSIX 兼容接口。

`make install-openssh` 会把 `sshd` 安装到 `/usr/sbin/sshd`，`sshd-session`/`sshd-auth` 安装到 `/usr/libexec`，`ssh-keygen`/`ssh`/`scp` 安装到 `/usr/bin`，同时写入默认 `/etc/ssh/sshd_config`、`/var/empty`、`/var/run`，并在宿主机用 `ssh-keygen` 生成测试用主机密钥（`build/openssh/hostkeys`）后安装到 `/etc/ssh/`，最后修正可执行位与私钥权限。`make package-openssh` 发布目录包 `openssh`，包含上述服务端/客户端程序、默认配置和 `/var/empty`、`/var/run` 占位目录，不包含主机密钥；通过 `cpm` 安装后，可在 CSOS 内执行：

```sh
ssh-keygen -t ed25519 -f /etc/ssh/ssh_host_ed25519_key -N ""
ssh-keygen -t rsa -b 3072 -f /etc/ssh/ssh_host_rsa_key -N ""
/usr/sbin/sshd -D -e
```

默认配置仅启用公钥认证（禁用密码与键盘交互认证），root 需配置 `/root/.ssh/authorized_keys`。OpenSSH 的 `allowed_user()` 会检查用户 shell 是否存在且可执行，`/bin/sh` 已随根盘安装（`make install sh`），支持 `-c`、脚本文件、交互输入、管道/重定向、变量/算术展开、`if`/`for`/`while`/函数及常用内建命令；`echo -e`、`printf`（含 `\e`、`\033`、`\x1b`、八进制/Unicode 转义与 `%b`）、`$'...'` ANSI-C 引用和 `PS1`/`PS2` 提示符均支持 ANSI 转义序列，可满足公钥认证、会话命令执行和交互登录。客户端 `ssh` 与 `scp` 已构建并验证：支持公钥认证执行远程命令及 `scp -O` 传统协议文件传输（默认 SFTP 模式需要服务端 `sftp-server`，当前未打包，建议使用 `scp -O`）。`/bin/terminal` 仅作为终端模拟器（窗口、渲染、滚动条、PTY 转发）：启动时在 PTY 中执行 `/bin/sh`（登录 shell `argv[0]` 为 `-sh`）并将键盘输入转发到 PTY，不再内置命令解析器。

init 已内置轻量服务管理器：启动时加载 `/etc/services/*.service`（`[Unit]`/`[Service]`/`[Install]` 子集），支持 `ExecStart=`、`WorkingDirectory=`、`Environment=`、`User=`/`Group=`、`Type=simple`、`StandardOutput=/StandardError=console|file:`、`After=`/`Requires=`/`Wants=` 依赖排序、`Restart=no|on-failure|always`、`RestartSec=`、60 秒内最多 5 次重启限制以及停止 5 秒超时后 `SIGKILL`。`/bin/service list|status|start|stop|restart|reload|enable|disable` 通过 `/run/service` 控制服务，enable/disable 标记保存在 `/var/lib/service/`。仓库提供 `assets/services/sshd.service` 与 `assets/services/redis.service`；默认 `make install` 与 `make iso` 已包含 OpenSSH/Redis 程序及这两个 unit 并随系统自动启动，`make install-services` 仍可单独重装 unit 到 `/etc/services/`。

用户系统包含 `/etc/passwd`、`/etc/group` 与 `/etc/shadow`：密码使用带盐 SHA-256 迭代哈希（`$csos$4096$...`）保存，默认账号 `root`（密码 `root`）与 `csos`（密码 `csos`），`sshd`/`nobody` 为锁定账号。内核在执行带 `S_ISUID`/`S_ISGID` 位的程序时设置对应 euid/egid，`su` 与 `passwd` 以 `4755` 安装；常用命令：

```sh
id [user]                 # 显示 uid/gid/附加组
whoami / groups [user]    # 当前用户与所属组
su [-l] [-c command] [user]
passwd [user]             # 修改自己的密码；root 可修改任意用户
useradd [-u uid] [-g gid] [-G groups] [-d home] [-s shell] [-c gecos] name
userdel [-r] user
usermod [-aG groups] [-G groups] [-d home] [-s shell] [-c gecos] [-g gid] [-u uid] [-l newname] user
groupadd [-g gid] group
groupdel group
```

`make install` 会把 `assets/shadow`、`assets/users/root` 与 `assets/users/home/csos` 安装到根盘（`/etc/shadow` 权限 `0600`）。

桌面登录界面由 compositor 的全屏模态 overlay 实现（`src/services/compositor/login.c`）：启动后先显示用户列表与密码输入框（用户来自 `/etc/passwd`，默认选中 `csos`，可点击用户或按 Tab/方向键切换，Enter 或点击“登录”提交），密码经 `userdb_check_login()` 校验并提示错误。登录会话通过 `spawn_req_t` 把用户名、uid、gid 传给 init，init 在启动 explorer/terminal/notepad/settings 前设置 `USER`/`LOGNAME`/`HOME`、附加组并执行 `setgid`/`setuid`，因此终端内 `id` 显示当前登录用户。开始菜单底部提供“锁屏”和“注销”入口，桌面下也可按 `Ctrl+Alt+L` 锁屏；锁屏时登录层拦截鼠标与键盘事件，验证成功后恢复原桌面；注销会关闭当前所有窗口并在返回登录界面前清除会话用户。

CSOS 内的包管理器 `cpm`（`src/cmd/cpm.c`）默认从 OSS 仓库 `https://csos-v2.oss-cn-beijing.aliyuncs.com/csos/packages` 安装软件包（可用 `CPM_REPO` 或 `/etc/cpm.conf` 的 `repo=<目录|URL>` 覆盖仓库地址）：

```sh
cpm update             # 刷新索引缓存
cpm list               # 查看可用包
cpm info sqlite3       # 查看包详情
cpm install sqlite3    # 校验并安装到 /bin/sqlite3
sqlite3                # 直接运行
cpm install binutils gcc   # 安装工具链（/usr/bin/{as,ld,ar,nm,gcc,cc,cpp}）
cpm installed          # 查看已安装包
cpm remove sqlite3     # 卸载
cpm install redis      # 安装 Redis（/bin/redis-server、/bin/redis-cli）
redis-server           # 直接启动 Redis 服务端
cpm install openssh    # 安装 OpenSSH 服务端（需在 CSOS 内生成主机密钥）
```

单个应用安装会同时更新 `DEXT4.img` 中对应路径和 `qemu/hda-contents` 中对应 ELF；可选应用名：`init compositor explorer terminal notepad settings ls cat rm mkdir mv rmdir touch arp ping tinycc cpm sh service services redis id whoami groups su passwd useradd userdel groupadd groupdel usermod font cjk sysroot openssh`。

#### 4.3 BaseTools 与 UEFI 程序（新开 cmd，在 edk2 目录）

每个新窗口都要先执行一次 `edksetup` 再 `build`，裸跑 `edksetup.bat`（不带 `VS2026`）会走默认的旧版 VS 环境：

```bat
cd /d D:\csos-v2-teach\edk2
edksetup.bat VS2026 Rebuild
build -a X64 -t VS2026 -b DEBUG -p CsosBootPkg\CsosBootPkg.dsc
build -a X64 -t VS2026 -b NOOPT -p OvmfPkg\OvmfPkgX64.dsc
```

- `Rebuild` 增量重编 BaseTools 的 C 工具（产物在 `BaseTools\Bin\Win32`），彻底重编用 `ForceRebuild`；日常只改代码时 `edksetup.bat VS2026` 即可；
- CsosBootPkg 产物：`Build\CsosBootPkg\DEBUG_VS2026\X64\EfiBoot.efi`、`GopMode.efi`；
- OVMF 产物：`Build\OvmfX64\NOOPT_VS2026\FV\OVMF.fd`。Makefile 写死的就是 `NOOPT_VS2026` 路径，不要换成 DEBUG/RELEASE 构建。

#### 4.4 磁盘镜像（首次必做）

`csfs create` 只生成空白镜像（无分区表），建好后用 TUI 建分区并格式化：

```bat
csfs create qemu\DEXT4.img 2G
csfs qemu\DEXT4.img
```

- `DEXT4.img`：MBR 分区表，第 1 分区占满整个磁盘（1MiB 对齐），格式化为 **ext4**，挂载为根目录 `/`；
- `make install` 会把 init、compositor、终端和字体等装入该分区；
- 分区/文件系统约定与 `qemu\hda-contents\csos.cfg` 保持一致：`root=hd0p0`、`mount hd0p0 / ext4`。

### 5. 运行

```bash
make qemu
```

启动前首次（以及用户程序、字体或 EDK2 产物更新后）需要先执行 `make install` 完成 OS 安装。

`make qemu` 只编译内核并把最新 `build/kernel.elf` 同步到 `qemu\hda-contents\kernel.elf`，然后启动 QEMU，不再编译全部用户程序，也不再调用 `csfs` 写 `DEXT4.img`。QEMU 带 `-s -S` 启动（暂停等待 gdb 连入 `127.0.0.1:1234`），配合 VS Code 里现成的 “QEMU Kernel (gdb)” 调试配置断点调试；不需要调试时去掉 `-s -S` 自行启动亦可。另有 `qemu.bat` 可在不重新构建时直接拉起虚拟机（仍需上述产物与镜像齐备）。

注：`make vbox`（生成 VirtualBox 镜像）另外依赖 `csos-image` 命令，不在 `csos-fsshell` 包内。

`make iso` 生成混合系统镜像 `build/csos.iso`（无需额外安装 ISO 制作工具，使用 Node 与 `csos-fsshell` 的磁盘/文件系统核心）：

- 镜像同时包含 GPT 分区表、ISO9660/El Torito 启动目录与 UEFI 启动镜像；
- `p0` 为 FAT32 ESP（含 `EFI/BOOT/BOOTX64.EFI`、`kernel.elf`、`csos.cfg`），UEFI 通过 El Torito no-emulation 从它启动；
- `p1` 为 ext4 根文件系统，内容与默认全量 `make install` 一致（基础系统、用户管理命令与 `/etc/shadow`、`/root`、`/home/csos`、OpenSSH 服务端/客户端与 Redis 服务及 `sshd`/`redis` 单元、TinyCC、sysroot；如 `qemu/hda-contents/fonts` 已暂存字体则一并打包）；`sshd` 配置使用 `PidFile none`，适配只读根文件系统下的自动启动；
- 内核 IDE 驱动支持 ATAPI CD-ROM（以 512 字节虚拟块读取整张光盘），`csos.cfg` 使用 `disk=ide`、`root=auto` 自动挂载 ext4 根分区。

可用 QEMU 的默认 PIIX IDE CD-ROM 直接启动验证：

```bash
qemu-system-x86_64 -m 2G -smp 4 -bios OVMF.fd -cdrom build/csos.iso
```

### 6. 常见问题

| 现象 | 原因与处理 |
| --- | --- |
| `PYTHON_COMMAND="py -3" does not exist` | 终端是装 Python 之前打开的，PATH 是旧快照；新开终端 |
| 初始化的是 Visual Studio 2022 而非 2026 | 在 VS2022 提示符里裸跑了 `edksetup.bat`；改用新开的普通 cmd 并带 `VS2026` 参数 |
| `Cannot find BaseTools Bin Win32` | 首次运行时的上游脚本误报（变量展开时序问题），后续汇总行里 `EDK_TOOLS_BIN` 正确即可，无视 |
| `error C2220 / C4819` | 中文代码页与 `/WX` 冲突；见第 3 节的 `/wd4819` 补丁 |
| `make: csfs: No such file or directory` | 未装 `csos-fsshell`，或其全局 bin 目录不在 PATH |
| `make install` 找不到 `qemu/DEXT4.img` | 未按 4.4 创建并分区格式化镜像 |