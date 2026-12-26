-- SPDX-License-Identifier: GPL-3.0-or-later
-- Run a musl-built tam-balm in an Alpine Linux virtual machine (OpenRC +
-- elogind + dbus), checking both with udevd (eudev) and without udevd.
-- Uses an Alpine image already on the machine; never fetches anything.
--
--   lua tests/vm-alpine.lua PATH/TO/tam-balm-musl [ALPINE_OUT_DIR]
--
-- ALPINE_OUT_DIR defaults to $TAM_ALPINE_IMAGE or
-- /data/scratch/row39f/out/alpine (containing boot.tar and root.tar.zst).

local BIN = assert(arg[1], "usage: lua tests/vm-alpine.lua MUSL_BIN [ALPINE_DIR]")
local ALPINE = arg[2] or os.getenv("TAM_ALPINE_IMAGE") or
    "/data/scratch/row39f/out/alpine"
local DIR = "build/vm-alpine"

local function sh(cmd)
    assert(os.execute(cmd), "failed: " .. cmd)
end

local function ok(msg)
    io.write("vm-alpine: ok: ", msg, "\n")
    io.flush()
end

local function file_exists(path)
    local f = io.open(path, "rb")
    if f then
        f:close()
        return true
    end
    return false
end

assert(file_exists(BIN), "musl tam-balm binary not found: " .. BIN)
assert(file_exists(ALPINE .. "/boot.tar") and
    file_exists(ALPINE .. "/root.tar.zst"),
    "existing Alpine image not found in " .. ALPINE)

-- Build an ephemeral ext4 disk image from the existing Alpine rootfs.
local function build_disk()
    sh("rm -rf '" .. DIR .. "' && mkdir -p '" .. DIR .. "/root' '" ..
        DIR .. "/boot'")
    sh("tar -xf '" .. ALPINE .. "/boot.tar' -C '" .. DIR .. "/boot'")
    local prep = table.concat({
        "fakeroot sh -eu -c '",
        "DIR=\"$1\"; BIN=\"$2\"; ALPINE=\"$3\"; ROOT=\"$DIR/root\"",
        "zstd -dc \"$ALPINE/root.tar.zst\" | tar -xf - -C \"$ROOT\" " ..
            "--exclude=\"./dev/*\" --exclude=\"./usr/lib/chromium*\" " ..
            "--exclude=\"./usr/share/doc/*\"",
        "echo \"tam:x:1000:1000:Tam:/home/tam:/bin/bash\" >> \"$ROOT/etc/passwd\"",
        "echo \"tam:x:1000:\" >> \"$ROOT/etc/group\"",
        "echo \"tam::1::::::\" >> \"$ROOT/etc/shadow\"",
        "mkdir -p \"$ROOT/home/tam\"",
        "printf \"PS1=\\\"\\$ \\\"\\nexport PATH=/usr/local/bin:/usr/bin:/bin\\n\" " ..
            "> \"$ROOT/home/tam/.bash_profile\"",
        "chown -R 1000:1000 \"$ROOT/home/tam\"",
        "mkdir -p \"$ROOT/usr/local/bin\"",
        "install -m 755 \"$BIN\" \"$ROOT/usr/local/bin/tam-balm\"",
        "printf \"#!/bin/sh\\nexec /bin/login -f tam\\n\" " ..
            "> \"$ROOT/usr/local/bin/autologin\"",
        "chmod 755 \"$ROOT/usr/local/bin/autologin\"",
        "rm -f \"$ROOT/etc/runlevels/default/sshd\" " ..
            "\"$ROOT/etc/runlevels/default/ntpd\" " ..
            "\"$ROOT/etc/runlevels/default/networkmanager\"",
        ": > \"$ROOT/etc/fstab\"",
        "cat > \"$ROOT/etc/inittab\" << EOF",
        "::sysinit:/sbin/openrc sysinit",
        "::sysinit:/sbin/openrc boot",
        "::wait:/sbin/openrc default",
        "tty1::respawn:/sbin/getty -n -l /usr/local/bin/autologin 38400 tty1",
        "tty2::respawn:/sbin/getty 38400 tty2",
        "ttyS0::respawn:/bin/sh -c \"stty -echo; echo READY; exec /bin/sh\"",
        "::ctrlaltdel:/sbin/reboot",
        "::shutdown:/sbin/openrc shutdown",
        "EOF",
        "truncate -s 3200M \"$DIR/disk.img\"",
        "mke2fs -q -t ext4 -d \"$ROOT\" \"$DIR/disk.img\"",
        "rm -rf \"$ROOT\"",
        "' _ '" .. DIR .. "' '" .. BIN .. "' '" .. ALPINE .. "'",
    }, "\n")
    sh(prep)
end

local function find_kernel()
    local p = assert(io.popen("ls '" .. DIR .. "'/boot/boot/vmlinuz-*-lts"))
    local k = (p:read("a"):gsub("%s+$", ""))
    p:close()
    local p2 = assert(io.popen("ls '" .. DIR .. "'/boot/boot/initramfs-*-lts.img"))
    local initrd = (p2:read("a"):gsub("%s+$", ""))
    p2:close()
    assert(k ~= "" and initrd ~= "", "kernel/initramfs missing in boot.tar")
    return k, initrd
end

build_disk()
local vmlinuz, initrd = find_kernel()

sh("cd '" .. DIR .. "' && rm -f mon.in mon.out ser.in ser.out && " ..
    "mkfifo mon.in mon.out ser.in ser.out")
sh(table.concat({
    "timeout 90 qemu-system-x86_64 -enable-kvm -cpu host",
    "-machine pc,vmport=off -m 1024 -smp 2 -nodefaults -no-reboot",
    "-display none -nic none",
    "-device VGA,edid=on,vgamem_mb=64,xres=1280,yres=720",
    "-kernel '" .. vmlinuz .. "' -initrd '" .. initrd .. "'",
    "-drive file='" .. DIR .. "/disk.img',if=virtio,format=raw,snapshot=on",
    "-append 'root=/dev/vda rw rootfstype=ext4 modules=virtio_blk,ext4 " ..
        "console=ttyS1 console=tty1 quiet'",
    "-monitor pipe:'" .. DIR .. "/mon' -serial pipe:'" .. DIR .. "/ser'",
    "-serial file:'" .. DIR .. "/kernel.log'",
    "</dev/null >/dev/null 2>'" .. DIR .. "/qemu.err' &",
}, " "))

local mon_in = assert(io.open(DIR .. "/mon.in", "w"))
local mon_out = assert(io.open(DIR .. "/mon.out", "r"))
local ser_in = assert(io.open(DIR .. "/ser.in", "w"))
local ser_out = assert(io.open(DIR .. "/ser.out", "r"))
mon_in:setvbuf("line")
ser_in:setvbuf("line")

local function read_until(f, pat)
    local buf = ""
    while true do
        local c = f:read(1)
        if not c then return buf, false end
        buf = buf .. c
        if buf:find(pat) then return buf, true end
    end
end

local function mon(s)
    mon_in:write(s .. "\n")
    read_until(mon_out, "%(qemu%) $")
end

local keys = {
    [" "] = "spc", ["\n"] = "ret", ["."] = "dot", ["/"] = "slash",
    ["-"] = "minus", ["_"] = "shift-minus", [">"] = "shift-dot",
    [";"] = "semicolon", ["="] = "equal", ["$"] = "shift-4",
    ["?"] = "shift-slash", ["'"] = "apostrophe", ['"'] = "shift-apostrophe",
}
local function type_text(text)
    for i = 1, #text do
        local ch = text:sub(i, i)
        local k = keys[ch]
        if not k then
            if ch:match("%u") then k = "shift-" .. ch:lower()
            elseif ch:match("[%l%d]") then k = ch end
        end
        if k then mon("sendkey " .. k) end
    end
end

local seq = 0
local function run(c)
    seq = seq + 1
    local m = "__DONE_" .. seq .. "__"
    ser_in:write(c .. "; printf '\\n" .. m .. ":%d\\n' $?\n")
    local out, done = read_until(ser_out, m .. ":%d+\r?\n")
    assert(done, "serial EOF during: " .. c)
    local rc = tonumber(out:match(m .. ":(%d+)"))
    out = out:gsub(m .. ":%d+\r?\n$", ""):gsub("\r", "")
    return out, rc
end

local function wait_for(what, cmd, tries)
    for _ = 1, (tries or 40) do
        local _, rc = run(cmd)
        if rc == 0 then return end
        run("sleep 0.25")
    end
    error("timed out waiting for " .. what)
end

local function checks()
    read_until(mon_out, "%(qemu%) $")
    local _, ready = read_until(ser_out, "READY\r?\n")
    assert(ready, "Alpine VM did not reach READY")

    wait_for("tam login shell on tty1", "pgrep -u tam bash")
    wait_for("elogind session for tam",
        "loginctl list-sessions --no-legend | grep -q 'tam.*tty1.*active'")
    ok("OpenRC, dbus, elogind and udevd started with active tty1 session")

    -- 1. With udevd running: tam-balm starts, runs a command, exits cleanly.
    type_text("tam-balm 2>/tmp/with-udev.err\n")
    wait_for("tam-balm to start with udevd", "pgrep -x tam-balm")
    run("sleep 0.8")
    type_text("echo ALPINE_OK > /tmp/ok\n")
    wait_for("command inside tam-balm to run", "grep -qx ALPINE_OK /tmp/ok")
    type_text("exit\n")
    wait_for("tam-balm to exit cleanly", "! pgrep -x tam-balm")
    ok("tam-balm starts, answers keyboard, and exits cleanly with udevd")

    -- 2. Without udevd: refuses immediately and politely, leaving tty1 alive.
    run("rc-service udev stop >/dev/null 2>&1 || true; " ..
        "pkill -x udevd 2>/dev/null || true; rm -rf /run/udev")
    type_text("tam-balm 2>/tmp/no-udev.err; echo $? > /tmp/no-udev.rc\n")
    -- Must refuse promptly (well under libinput's 3s-per-device hang).
    wait_for("tam-balm to refuse promptly without udevd",
        "test -s /tmp/no-udev.rc", 12)
    local rc_text = run("cat /tmp/no-udev.rc")
    local err_text = run("cat /tmp/no-udev.err")
    assert(rc_text:match("1"), "expected exit 1 without udevd, got: " .. rc_text)
    assert(err_text:find("udevd", 1, true),
        "expected udevd message, got: " .. err_text)
    assert(not err_text:find("libinput bug", 1, true),
        "unexpected libinput hang spam: " .. err_text)
    ok("without udevd, tam-balm refuses promptly: " ..
        err_text:gsub("^.*tam%-balm: ", "tam-balm: "):gsub("%s+$", ""))

    -- Verify the text console is untouched and still answers keyboard input.
    type_text("echo TTY_ALIVE > /tmp/alive\n")
    wait_for("tty1 shell after refusal", "grep -qx TTY_ALIVE /tmp/alive", 12)
    ok("text console remains usable after refusal")
end

local passed, err = xpcall(checks, debug.traceback)
mon_in:write("quit\n")
mon_out:read("a")
if not passed then
    io.stderr:write("vm-alpine: FAILED: ", tostring(err), "\n")
    os.exit(1)
end
