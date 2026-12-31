#!/usr/bin/env node
/*
 * mkiso.mjs：生成可 UEFI 启动的 CSOS 系统镜像（混合 ISO）。
 *
 * 布局（512 字节扇区）：
 *   0..15           ISO9660 系统区（含 GPT 保护 MBR / 主 GPT 头与分区表）
 *   16..            ISO9660 卷描述符、路径表、根目录、El Torito 启动目录
 *   2048..          p0 FAT32 ESP（El Torito no-emulation 启动镜像）
 *   ...             p1 ext4 根文件系统
 *   末尾 1 MiB      保留给 GPT 备份头与备份分区表
 *
 * 启动时 UEFI 通过 El Torito 加载 p0 中的 EFI/BOOT/BOOTX64.EFI，
 * EfiBoot 读取 csos.cfg 与 kernel.elf；内核的 IDE 驱动以 512 字节虚拟块
 * 读取同一张光盘上的 GPT/ext4 分区并挂载根文件系统（csos.cfg 中 root=auto）。
 */
import fs from "node:fs";
import path from "node:path";
import { execFileSync } from "node:child_process";
import { pathToFileURL } from "node:url";

const TWO_K = 2048;
const SECTOR = 512;
const MIB = 1024 * 1024;

const ISO_HEAD_SECTORS = 1 * MIB / SECTOR;      /* 1 MiB: ISO 元数据区 + GPT 起始区 */
const FAT_PART_SECTORS = 64 * MIB / SECTOR;     /* 64 MiB FAT32 ESP */
const ROOT_PART_SECTORS = 256 * MIB / SECTOR;   /* 256 MiB ext4 根文件系统（含 OpenSSH/Redis） */
const TAIL_SECTORS = 1 * MIB / SECTOR;          /* GPT 备份表预留 */
const FAT_START = ISO_HEAD_SECTORS;
const ROOT_START = FAT_START + FAT_PART_SECTORS;
const TOTAL_SECTORS = ROOT_START + ROOT_PART_SECTORS + TAIL_SECTORS;

const ISO_LBA_PVD = 16;
const ISO_LBA_BOOT = 17;
const ISO_LBA_TERM = 18;
const ISO_LBA_PATH_L = 19;
const ISO_LBA_PATH_M = 20;
const ISO_LBA_ROOT = 21;
const ISO_LBA_CATALOG = 22;
const ISO_LBA_README = 23;
const ISO_LBA_CFG = 24;

const CFG_TEXT = [
    "pmm=bitmap",
    "disk=ide",
    "root=auto",
    "init=/sbin/init",
    "debug=serial",
    "timeout=3",
    "resolution=1920x1080",
    "render=gop",
    "",
].join("\n");

const README_TEXT = [
    "CSOS system ISO",
    "",
    "This image is a hybrid UEFI-bootable ISO:",
    "  - UEFI boots the El Torito FAT32 ESP image via /BOOT.IMG.",
    "  - CSOS kernel mounts the ext4 root partition (GPT partition 2).",
    "  - /CSOS.CFG is the ISO boot configuration.",
    "",
    "QEMU example:",
    "  qemu-system-x86_64 -m 2G -smp 4 -bios OVMF.fd -cdrom build/csos.iso",
    "",
].join("\n");

function findModuleRoot()
{
    const candidates = [];
    if (process.env.CSOS_FSSHELL_MODULE)
        candidates.push(process.env.CSOS_FSSHELL_MODULE);
    candidates.push(path.join(path.dirname(process.execPath), "node_modules", "csos-fsshell"));
    try
    {
        const npmRoot = execFileSync(process.platform === "win32" ? "npm.cmd" : "npm",
                                     ["root", "-g"], { encoding: "utf8" }).trim();
        if (npmRoot)
            candidates.push(path.join(npmRoot, "csos-fsshell"));
    }
    catch
    {
        /* ignore */
    }
    for (const c of candidates)
    {
        if (c && fs.existsSync(path.join(c, "dist", "core", "image.js")))
            return c;
    }
    throw new Error("cannot locate csos-fsshell package (install csos-fsshell or set CSOS_FSSHELL_MODULE)");
}

function parseArgs(argv)
{
    const opts = {};
    for (let i = 0; i < argv.length; i++)
    {
        const a = argv[i];
        if (!a.startsWith("--"))
            throw new Error(`unknown argument: ${a}`);
        const key = a.slice(2);
        const val = argv[++i];
        if (val === undefined)
            throw new Error(`missing value for --${key}`);
        opts[key] = val;
    }
    if (!opts.out)
        throw new Error("usage: mkiso.mjs --out <iso> --boot-efi <BOOTX64.EFI> [--kernel <kernel.elf>]");
    return opts;
}

function requireFile(p, what)
{
    if (!fs.existsSync(p) || !fs.statSync(p).isFile())
        throw new Error(`${what} not found: ${p}`);
    return p;
}

function writeBoth16(buf, off, v)
{
    buf.writeUInt16LE(v, off);
    buf.writeUInt16BE(v, off + 2);
}

function writeBoth32(buf, off, v)
{
    buf.writeUInt32LE(v >>> 0, off);
    buf.writeUInt32BE(v >>> 0, off + 4);
}

function isoDateNow()
{
    const d = new Date();
    return [
        Math.max(0, Math.min(255, d.getUTCFullYear() - 1900)),
        d.getUTCMonth() + 1,
        d.getUTCDate(),
        d.getUTCHours(),
        d.getUTCMinutes(),
        d.getUTCSeconds(),
        0,
    ];
}

function dirRecord(extentLba, dataLen, flags, name)
{
    const nameBuf = Buffer.isBuffer(name) ? name : Buffer.from(name, "ascii");
    let len = 33 + nameBuf.length;
    if (len & 1)
        len++;
    const b = Buffer.alloc(len);
    b[0] = len;
    b[1] = 0;
    writeBoth32(b, 2, extentLba);
    writeBoth32(b, 10, dataLen);
    const date = isoDateNow();
    for (let i = 0; i < 7; i++)
        b[18 + i] = date[i];
    b[25] = flags;
    b[26] = 0;
    b[27] = 0;
    writeBoth16(b, 28, 1);
    b[32] = nameBuf.length;
    nameBuf.copy(b, 33);
    return b;
}

function buildPvd(volumeBlocks, rootLba)
{
    const b = Buffer.alloc(TWO_K);
    b[0] = 1;
    b.write("CD001", 1, "ascii");
    b[6] = 1;
    b.write("CSOS", 8, "ascii");
    b.write("CSOS_ISO", 40, "ascii");
    writeBoth32(b, 80, volumeBlocks);
    writeBoth16(b, 120, 1);
    writeBoth16(b, 124, 1);
    writeBoth16(b, 128, TWO_K);
    writeBoth32(b, 132, 10);
    b.writeUInt32LE(ISO_LBA_PATH_L, 140);
    b.writeUInt32LE(0, 144);
    b.writeUInt32BE(ISO_LBA_PATH_M, 148);
    b.writeUInt32BE(0, 152);
    dirRecord(rootLba, TWO_K, 0x02, Buffer.from([0])).copy(b, 156);
    const ts = Buffer.from("2026010100000000", "ascii");
    ts.copy(b, 813);
    b[829] = 0;
    ts.copy(b, 830);
    b[846] = 0;
    ts.copy(b, 847);
    b[863] = 0;
    ts.copy(b, 864);
    b[880] = 0;
    b[881] = 1;
    return b;
}

function buildBootRecord(catalogLba2k)
{
    const b = Buffer.alloc(TWO_K);
    b[0] = 0;
    b.write("CD001", 1, "ascii");
    b[6] = 1;
    b.write("EL TORITO SPECIFICATION", 7, "ascii");
    b.writeUInt32LE(catalogLba2k, 71);
    return b;
}

function buildTerminator()
{
    const b = Buffer.alloc(TWO_K);
    b[0] = 0xff;
    b.write("CD001", 1, "ascii");
    b[6] = 1;
    return b;
}

function buildPathTable(bigEndian)
{
    const b = Buffer.alloc(10);
    b[0] = 1;
    b[1] = 0;
    if (bigEndian)
        b.writeUInt32BE(ISO_LBA_ROOT, 2);
    else
        b.writeUInt32LE(ISO_LBA_ROOT, 2);
    if (bigEndian)
        b.writeUInt16BE(1, 6);
    else
        b.writeUInt16LE(1, 6);
    b[8] = 0;
    b[9] = 0;
    return b;
}

function buildRootDir(extentBootImg, lenBootImg, lenReadme, lenCfg)
{
    const b = Buffer.alloc(TWO_K);
    let off = 0;
    const put = (rec) => {
        rec.copy(b, off);
        off += rec.length;
    };
    put(dirRecord(ISO_LBA_ROOT, TWO_K, 0x02, Buffer.from([0])));
    put(dirRecord(ISO_LBA_ROOT, TWO_K, 0x02, Buffer.from([1])));
    put(dirRecord(ISO_LBA_README, lenReadme, 0, "README.TXT;1"));
    put(dirRecord(ISO_LBA_CFG, lenCfg, 0, "CSOS.CFG;1"));
    put(dirRecord(extentBootImg, lenBootImg, 0, "BOOT.IMG;1"));
    return b;
}

function buildBootCatalog(bootImgLba2k, bootImgBlocks2k)
{
    const b = Buffer.alloc(TWO_K);
    /* Validation Entry (32 bytes) */
    b[0] = 0x01;
    b[1] = 0xef; /* EFI platform */
    b.write("CSOS", 4, "ascii");
    b.writeUInt16LE(0, 28);
    b[30] = 0x55;
    b[31] = 0xaa;
    let sum = 0;
    for (let i = 0; i < 16; i++)
        sum = (sum + b.readUInt16LE(i * 2)) & 0xffff;
    b.writeUInt16LE((0x10000 - sum) & 0xffff, 28);

    /* Initial/Default Entry (32 bytes) */
    const e = 32;
    b[e] = 0x88; /* bootable */
    b[e + 1] = 0x00; /* no emulation */
    b.writeUInt16LE(0, e + 2); /* load segment */
    b[e + 4] = 0; /* system type */
    b[e + 5] = 0;
    b.writeUInt16LE(bootImgBlocks2k & 0xffff, e + 6);
    b.writeUInt32LE(bootImgLba2k, e + 8);
    return b;
}

async function main()
{
    const opts = parseArgs(process.argv.slice(2));
    const root = process.cwd();
    const out = path.resolve(root, opts.out);
    const kernel = path.resolve(root, opts.kernel ?? "build/kernel.elf");
    const bootEfiArg = opts["boot-efi"];
    if (!bootEfiArg)
        throw new Error("--boot-efi is required");
    const bootEfi = path.resolve(root, bootEfiArg);
    requireFile(kernel, "kernel.elf");
    requireFile(bootEfi, "BOOTX64.EFI");

    const moduleRoot = findModuleRoot();
    const mod = async (rel) => import(pathToFileURL(path.join(moduleRoot, "dist", rel)).href);
    const { DiskImage } = await mod("core/image.js");
    const { inspectDisk, initPartitionTable, addPartition } = await mod("core/disk.js");
    const { Ext4Volume } = await mod("core/ext4/reader.js");
    const { Ext4Writer } = await mod("core/ext4/writer.js");
    const { FatVolume } = await mod("core/fat/reader.js");
    const { FatWriter } = await mod("core/fat/writer.js");
    const { importHostEntry } = await mod("core/import.js");

    fs.mkdirSync(path.dirname(out), { recursive: true });
    try { fs.unlinkSync(out); } catch (e) { if (e.code !== "ENOENT") throw e; }

    const totalBytes = TOTAL_SECTORS * SECTOR;
    const img = await DiskImage.create(out, totalBytes);
    console.log(`[iso] 创建镜像 ${out} (${(totalBytes / MIB).toFixed(0)} MiB, GPT+ISO9660+El Torito)`);
    try
    {
        await initPartitionTable(img, "gpt");
        await addPartition(img, { startLba: FAT_START, sectors: FAT_PART_SECTORS, fs: "FAT32", label: "CSOS_EFI" });
        await addPartition(img, { startLba: ROOT_START, sectors: ROOT_PART_SECTORS, fs: "ext4", label: "CSOS" });

        const summary = await inspectDisk(img);
        const fatVol = summary.volumes.find((v) => v.kind === "partition" && v.startLba === FAT_START);
        const extVol = summary.volumes.find((v) => v.kind === "partition" && v.startLba === ROOT_START);
        if (!fatVol || !extVol)
            throw new Error("failed to locate ISO FAT/ext4 partitions");

        /* 临时 csos.cfg 文件（供 FAT 与 ISO9660 根目录共用） */
        const tmpCfg = path.join(path.dirname(out), ".iso-csos.cfg");
        fs.writeFileSync(tmpCfg, CFG_TEXT, "ascii");

        /* ---- p0 FAT32 ESP：UEFI 启动文件 ---- */
        {
            const reader = await FatVolume.open(img, fatVol.fs);
            const writer = await FatWriter.open(img, fatVol.fs);
            const imp = (src, dst) => importHostEntry(reader, writer, false, src, dst, { mkdirs: true, overwrite: true });
            await imp(bootEfi, "/EFI/BOOT/BOOTX64.EFI");
            await imp(kernel, "/kernel.elf");
            await imp(tmpCfg, "/csos.cfg");
            console.log("[iso] p0 FAT32 ESP: EFI/BOOT/BOOTX64.EFI, kernel.elf, csos.cfg");
        }

        /* ---- p1 ext4 根文件系统：与 make install 安装内容一致 ---- */
        {
            const reader = await Ext4Volume.open(img, extVol.fs);
            const writer = await Ext4Writer.open(img, extVol.fs);
            const imp = (src, dst) => {
                const host = path.resolve(root, src);
                if (!fs.existsSync(host))
                    throw new Error(`missing rootfs source: ${src}`);
                return importHostEntry(reader, writer, true, host, dst, { mkdirs: true, overwrite: true });
            };
            const impOptional = (src, dst) => {
                const host = path.resolve(root, src);
                if (fs.existsSync(host))
                    return importHostEntry(reader, writer, true, host, dst, { mkdirs: true, overwrite: true });
                return Promise.resolve();
            };

            const files = [
                ["build/init.elf", "/sbin/init"],
                ["build/compositor.elf", "/sbin/compositor"],
                ["build/explorer.elf", "/bin/explorer"],
                ["build/terminal.elf", "/bin/terminal"],
                ["build/notepad.elf", "/bin/notepad"],
                ["build/settings.elf", "/bin/settings"],
                ["build/ls.elf", "/bin/ls"],
                ["build/cat.elf", "/bin/cat"],
                ["build/rm.elf", "/bin/rm"],
                ["build/mkdir.elf", "/bin/mkdir"],
                ["build/mv.elf", "/bin/mv"],
                ["build/rmdir.elf", "/bin/rmdir"],
                ["build/touch.elf", "/bin/touch"],
                ["build/arp.elf", "/bin/arp"],
                ["build/ping.elf", "/bin/ping"],
                ["build/nslookup.elf", "/bin/nslookup"],
                ["build/dig.elf", "/bin/dig"],
                ["build/wget.elf", "/bin/wget"],
                ["build/ifconfig.elf", "/bin/ifconfig"],
                ["build/route.elf", "/bin/route"],
                ["build/netstat.elf", "/bin/netstat"],
                ["build/hosts.elf", "/bin/hosts"],
                ["build/resolvconf.elf", "/bin/resolvconf"],
                ["build/cpm.elf", "/bin/cpm"],
                ["build/sh.elf", "/bin/sh"],
                ["build/service.elf", "/bin/service"],
                ["build/redis-server.elf", "/bin/redis-server"],
                ["build/redis-cli.elf", "/bin/redis-cli"],
                ["build/openssh/sshd", "/usr/sbin/sshd"],
                ["build/openssh/sshd-session", "/usr/libexec/sshd-session"],
                ["build/openssh/sshd-auth", "/usr/libexec/sshd-auth"],
                ["build/openssh/ssh-keygen", "/usr/bin/ssh-keygen"],
                ["build/openssh/ssh", "/usr/bin/ssh"],
                ["build/openssh/scp", "/usr/bin/scp"],
                ["assets/ssh/sshd_config", "/etc/ssh/sshd_config"],
                ["build/openssh/hostkeys/ssh_host_ed25519_key", "/etc/ssh/ssh_host_ed25519_key"],
                ["build/openssh/hostkeys/ssh_host_ed25519_key.pub", "/etc/ssh/ssh_host_ed25519_key.pub"],
                ["build/openssh/hostkeys/ssh_host_rsa_key", "/etc/ssh/ssh_host_rsa_key"],
                ["build/openssh/hostkeys/ssh_host_rsa_key.pub", "/etc/ssh/ssh_host_rsa_key.pub"],
                ["assets/ssh/var-empty", "/var/empty"],
                ["assets/ssh/var-run", "/var/run"],
                ["assets/services/sshd.service", "/etc/services/sshd.service"],
                ["assets/services/redis.service", "/etc/services/redis.service"],
                ["assets/services/var-log/README", "/var/log/README"],
                ["build/tinycc/tcc.elf", "/bin/tcc"],
                ["build/tinycc/libtcc1.a", "/usr/lib/tcc/libtcc1.a"],
                ["third_party/tinycc/include", "/usr/lib/tcc/include"],
                ["third_party/tinycc/tcclib.h", "/usr/lib/tcc/include/tcclib.h"],
                ["build/tinycc/libtcc.a", "/usr/lib/libtcc.a"],
                ["third_party/tinycc/libtcc.h", "/usr/include/libtcc.h"],
                ["assets/icons.cfg", "/etc/icons.cfg"],
                ["assets/icons", "/etc/icons"],
                ["assets/desktop.cfg", "/etc/desktop.cfg"],
                ["assets/pictures/desktop.jpg", "/etc/pictures/desktop.jpg"],
                ["assets/passwd", "/etc/passwd"],
                ["assets/group", "/etc/group"],
                ["assets/shadow", "/etc/shadow"],
                ["assets/users/root", "/root"],
                ["assets/users/home/csos", "/home/csos"],
                ["build/id.elf", "/bin/id"],
                ["build/whoami.elf", "/bin/whoami"],
                ["build/groups.elf", "/bin/groups"],
                ["build/su.elf", "/bin/su"],
                ["build/passwd.elf", "/bin/passwd"],
                ["build/useradd.elf", "/bin/useradd"],
                ["build/userdel.elf", "/bin/userdel"],
                ["build/groupadd.elf", "/bin/groupadd"],
                ["build/groupdel.elf", "/bin/groupdel"],
                ["build/usermod.elf", "/bin/usermod"],
                ["build/sysroot/usr/include", "/usr/include"],
                ["build/sysroot/usr/lib", "/usr/lib"],
            ];
            for (const [src, dst] of files)
                await imp(src, dst);
            await impOptional("qemu/hda-contents/fonts/mono.ttf", "/fonts/mono.ttf");
            await impOptional("qemu/hda-contents/fonts/cjk.ttf", "/fonts/cjk.ttf");

            /* 可执行文件与私钥补权限位（Windows 宿主机不保留 POSIX 权限位） */
            const modes = [
                ...["/sbin/init", "/sbin/compositor",
                    "/bin/explorer", "/bin/terminal", "/bin/notepad", "/bin/settings",
                    "/bin/tcc", "/bin/ls", "/bin/cat", "/bin/rm", "/bin/mkdir", "/bin/mv",
                    "/bin/rmdir", "/bin/touch", "/bin/arp", "/bin/ping", "/bin/nslookup",
                    "/bin/dig", "/bin/wget", "/bin/ifconfig", "/bin/route", "/bin/netstat",
                    "/bin/hosts", "/bin/resolvconf", "/bin/cpm", "/bin/sh", "/bin/service",
                    "/bin/redis-server", "/bin/redis-cli",
                    "/bin/id", "/bin/whoami", "/bin/groups",
                    "/bin/useradd", "/bin/userdel", "/bin/groupadd", "/bin/groupdel", "/bin/usermod",
                    "/usr/sbin/sshd", "/usr/libexec/sshd-session", "/usr/libexec/sshd-auth",
                    "/usr/bin/ssh-keygen", "/usr/bin/ssh", "/usr/bin/scp"].map((p) => [p, 0o755]),
                ["/bin/su", 0o4755],
                ["/bin/passwd", 0o4755],
                ["/etc/shadow", 0o600],
                ["/etc/ssh/ssh_host_ed25519_key", 0o600],
                ["/etc/ssh/ssh_host_rsa_key", 0o600],
            ];
            const vreader = writer.volume;
            for (const [p, mode] of modes)
            {
                const parts = p.split("/").filter((s) => s.length > 0);
                let dir;
                let ok = true;
                for (let i = 0; i < parts.length - 1; i++)
                {
                    const entries = await vreader.readDirectory(dir);
                    const ent = entries.find((e) => e.name === parts[i] && e.isDir);
                    if (!ent)
                    {
                        ok = false;
                        break;
                    }
                    dir = ent.cluster;
                }
                if (!ok)
                    continue;
                const entries = await vreader.readDirectory(dir);
                const ent = entries.find((e) => e.name === parts[parts.length - 1]);
                if (!ent)
                    continue;
                const { rec, raw } = await writer.fs.readInode(ent.cluster);
                rec.mode = (rec.mode & 0xf000) | mode;
                await writer.fs.writeInode(ent.cluster, rec, raw);
            }
            console.log("[iso] p1 ext4 rootfs: 基础系统、OpenSSH 服务端/客户端、Redis 服务、TinyCC、sysroot、字体已写入");
        }

        /* ---- ISO9660 + El Torito 元数据（位于 1 MiB 引导保留区） ---- */
        const readmeBuf = Buffer.from(README_TEXT, "ascii");
        const cfgBuf = Buffer.from(CFG_TEXT, "ascii");
        if (readmeBuf.length > TWO_K || cfgBuf.length > TWO_K)
            throw new Error("iso metadata text too large");

        const totalBlocks2k = totalBytes / TWO_K;
        const pvd = buildPvd(totalBlocks2k, ISO_LBA_ROOT);
        const bootRecord = buildBootRecord(ISO_LBA_CATALOG);
        const terminator = buildTerminator();
        const pathL = buildPathTable(false);
        const pathM = buildPathTable(true);
        const rootDir = buildRootDir(FAT_START / 4, FAT_PART_SECTORS / 4,
                                     readmeBuf.length, cfgBuf.length);
        const catalog = buildBootCatalog(FAT_START / 4, FAT_PART_SECTORS / 4);

        const writeAt = async (lba2k, buf) => img.write(lba2k * TWO_K, buf);
        await writeAt(ISO_LBA_PVD, pvd);
        await writeAt(ISO_LBA_BOOT, bootRecord);
        await writeAt(ISO_LBA_TERM, terminator);
        await writeAt(ISO_LBA_PATH_L, pathL);
        await writeAt(ISO_LBA_PATH_M, pathM);
        await writeAt(ISO_LBA_ROOT, rootDir);
        await writeAt(ISO_LBA_CATALOG, catalog);
        await writeAt(ISO_LBA_README, readmeBuf);
        await writeAt(ISO_LBA_CFG, cfgBuf);

        try { fs.unlinkSync(tmpCfg); } catch { /* ignore */ }

        console.log(`[iso] 完成：${out}`);
        console.log(`[iso] 启动镜像 FAT p0 LBA=${FAT_START} (${(FAT_PART_SECTORS * SECTOR / MIB).toFixed(0)} MiB), ` +
                    `ext4 p1 LBA=${ROOT_START} (${(ROOT_PART_SECTORS * SECTOR / MIB).toFixed(0)} MiB)`);
    }
    finally
    {
        await img.close().catch(() => {});
    }
}

main().catch((e) => {
    console.error(`[iso] 错误：${e instanceof Error ? e.stack || e.message : String(e)}`);
    process.exitCode = 1;
});
