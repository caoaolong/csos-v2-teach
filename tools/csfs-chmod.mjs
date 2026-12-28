#!/usr/bin/env node
/*
 * csfs-chmod.mjs <image> <partition> <octal-mode> <path>...
 *
 * Change permission bits of files already present in an ext4 partition of a
 * CSOS disk image.  Used by the Makefile install-* rules (Windows does not
 * carry POSIX executable bits through csfs cp).
 */
import path from "node:path";
import fs from "node:fs";
import { execFileSync } from "node:child_process";
import { pathToFileURL } from "node:url";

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

const root = findModuleRoot();
const mod = async (rel) => import(pathToFileURL(path.join(root, "dist", rel)).href);
const { DiskImage } = await mod("core/image.js");
const { inspectDisk } = await mod("core/disk.js");
const { Ext4Writer } = await mod("core/ext4/writer.js");
const { isExt4 } = await mod("core/fs.js");

const argv = process.argv.slice(2);
if (argv.length < 4)
{
    console.error("usage: csfs-chmod.mjs <image> <partition> <octal-mode> <path>...");
    process.exit(2);
}
const imagePath = path.resolve(argv[0]);
const partition = Number(argv[1]);
const mode = parseInt(argv[2], 8);
if (!Number.isFinite(partition) || partition < 1 || !Number.isFinite(mode))
{
    console.error("csfs-chmod: bad partition or mode");
    process.exit(2);
}
const paths = argv.slice(3);

const img = await DiskImage.open(imagePath);
if (!img.writable)
{
    console.error("csfs-chmod: image is not writable");
    process.exit(1);
}
try
{
    const summary = await inspectDisk(img);
    const volumes = summary.volumes.filter((v) => v.fs !== null && v.kind !== "free");
    const vol = volumes.find((v) => v.kind === "partition" ? v.slot + 1 === partition
                                                            : (partition === 1 || partition === 0));
    if (!vol)
        throw new Error(`partition ${partition} not found`);
    if (!isExt4(vol.fs))
        throw new Error("csfs-chmod only supports ext4 volumes");
    const writer = await Ext4Writer.open(img, vol.fs);
    const reader = writer.volume;

    for (const p of paths)
    {
        const parts = p.split("/").filter((s) => s.length > 0);
        if (parts.length === 0)
            throw new Error(`bad path: ${p}`);
        let dir;
        for (let i = 0; i < parts.length - 1; i++)
        {
            const entries = await reader.readDirectory(dir);
            const ent = entries.find((e) => e.name === parts[i] && e.isDir);
            if (!ent)
                throw new Error(`path not found: ${p}`);
            dir = ent.cluster;
        }
        const entries = await reader.readDirectory(dir);
        const ent = entries.find((e) => e.name === parts[parts.length - 1]);
        if (!ent)
            throw new Error(`path not found: ${p}`);
        const { rec, raw } = await writer.fs.readInode(ent.cluster);
        rec.mode = (rec.mode & 0xf000) | (mode & 0xfff);
        await writer.fs.writeInode(ent.cluster, rec, raw);
        console.log(`[csfs-chmod] ${p} mode=${mode.toString(8).padStart(4, "0")}`);
    }
}
finally
{
    await img.close().catch(() => {});
}
