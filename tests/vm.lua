-- SPDX-License-Identifier: GPL-3.0-or-later
-- Run tam-balm in a virtual machine: a real kernel, VT, logind session and
-- display, without touching this computer's. The machine boots this
-- computer's kernel and /usr (read-only) with an empty /etc, keeps
-- everything in memory, and has no disk and no network.
--
--   lua tests/vm.lua build/tam-balm
--
-- Screenshots are left in build/vm/.

local BIN = arg[1] or "build/tam-balm"
local DIR = "build/vm"
local WIDTH, HEIGHT = 1280, 720
local BACKGROUND = "\x1a\x1b\x26" -- the terminal's background color
local MEMORY_LIMIT_KB = 37478     -- half of tam-pane plus one tam-last

local function sh(command)
    assert(os.execute(command), "failed: " .. command)
end

local function capture(command)
    local pipe = assert(io.popen(command))
    local text = pipe:read("a")
    pipe:close()
    return (text:gsub("%s+$", ""))
end

local function write(path, text)
    local file = assert(io.open(path, "w"))
    assert(file:write(text))
    file:close()
end

local function read(path)
    local file = assert(io.open(path, "rb"))
    local text = file:read("a")
    file:close()
    return text
end

-- Files for the machine -------------------------------------------------

local function skeleton(root)
    local etc = root .. "/skel/etc"
    sh("mkdir -p " .. etc .. "/pam.d " .. etc ..
        "/systemd/system/getty@.service.d " .. etc ..
        "/systemd/system/autovt@.service.d " .. etc ..
        "/systemd/system/getty.target.wants " .. etc ..
        "/systemd/system/multi-user.target.wants")
    write(etc .. "/passwd", "root:x:0:0::/root:/usr/bin/bash\n" ..
        "tam:x:1000:1000::/home/tam:/usr/bin/bash\n")
    write(etc .. "/group", "root:x:0:\ntty:x:5:\ntam:x:1000:\n")
    write(etc .. "/shadow", "root::1::::::\ntam::1::::::\n")
    write(etc .. "/machine-id", ("0123456789abcdef"):rep(2) .. "\n")
    write(etc .. "/hostname", "tam-balm-test\n")
    write(etc .. "/os-release", "ID=test\nPRETTY_NAME=Test\n")
    write(etc .. "/nsswitch.conf", "passwd: files\ngroup: files\n")
    local pam = "auth required pam_permit.so\naccount required " ..
        "pam_permit.so\npassword required pam_permit.so\n" ..
        "session required pam_systemd.so\n"
    write(etc .. "/pam.d/login", pam)
    write(etc .. "/pam.d/systemd-user", pam)
    write(etc .. "/pam.d/other", pam)
    local units = etc .. "/systemd/system/"
    for _, name in ipairs({ "getty", "autovt" }) do
        write(units .. name .. "@.service.d/autologin.conf",
            "[Service]\nExecStart=\nExecStart=-/usr/bin/agetty " ..
            "--autologin tam --noclear %I linux\n")
    end
    sh("ln -s /usr/lib/systemd/system/getty@.service '" .. units ..
        "getty.target.wants/getty@tty1.service'")
    sh("ln -s /usr/lib/systemd/system/getty@.service '" .. units ..
        "autovt@.service'")
    sh("ln -s /usr/lib/systemd/system/multi-user.target " .. units ..
        "default.target")
    sh("ln -s /usr/lib/systemd/system/dbus-broker.service " .. units ..
        "dbus.service")
    -- A root shell on the serial port, for this script.
    write(units .. "control.service", "[Service]\nExecStart=/usr/bin/bash " ..
        "-c 'stty -echo; echo READY; exec bash --norc --noediting'\n" ..
        "StandardInput=tty-force\nStandardOutput=tty\n" ..
        "StandardError=null\nTTYPath=/dev/ttyS0\n" ..
        "Environment=PATH=/share:/usr/bin PS1= TERM=dumb\n")
    sh("ln -s ../control.service " .. units ..
        "multi-user.target.wants/control.service")
end

local function build_image(kernel)
    local root = DIR .. "/root"
    sh("rm -rf " .. DIR .. " && mkdir -p " .. root .. " " .. DIR ..
        "/share && cd " .. root .. " && mkdir modules usr proc new dev")
    sh("cc -O1 -static -o " .. root .. "/init tests/vm/init.c")
    sh("cp tests/vm/setup.sh " .. root)
    sh("ln -s usr/bin " .. root .. "/bin && ln -s usr/lib " .. root ..
        "/lib && ln -s usr/lib " .. root .. "/lib64")
    local order, seen = {}, {}
    for _, module in ipairs({ "9p", "9pnet_virtio" }) do
        local list = capture("modprobe -S " .. kernel .. " --show-depends " ..
            module)
        for path in list:gmatch("insmod (%S+)") do
            if not seen[path] then
                seen[path] = true
                sh("cp " .. path .. " " .. root .. "/modules/")
                order[#order + 1] = "/modules/" .. path:match("[^/]+$")
            end
        end
    end
    write(root .. "/modules/order", table.concat(order, "\n") .. "\n")
    skeleton(root)
    sh("cp " .. BIN .. " " .. DIR .. "/share/tam-balm")
    local clam = capture("command -v tam-clam")
    if clam ~= "" then
        sh("cp '" .. clam .. "' " .. DIR .. "/share/tam-clam")
    end
    sh("cd " .. root .. " && find . | cpio -o -H newc -R 0:0 --quiet " ..
        "> ../initrd")
end

-- Talking to the machine ------------------------------------------------

local machine = {}

local function start(kernel)
    sh("cd " .. DIR .. " && mkfifo mon.in mon.out ser.in ser.out")
    sh(table.concat({ "timeout 75 qemu-system-x86_64 -enable-kvm -cpu host",
        "-m 1024 -smp 2 -nodefaults -no-reboot -display none -nic none",
        "-device VGA,edid=on,vgamem_mb=64,xres=" .. WIDTH .. ",yres=" ..
            HEIGHT,
        "-kernel /usr/lib/modules/" .. kernel .. "/vmlinuz",
        "-initrd " .. DIR .. "/initrd",
        "-append 'console=ttyS1 console=tty1 quiet panic=-1 rdinit=/init'",
        "-monitor pipe:" .. DIR .. "/mon -serial pipe:" .. DIR .. "/ser",
        "-serial file:" .. DIR .. "/kernel.log",
        "-virtfs local,path=/usr,mount_tag=usr,security_model=none," ..
            "readonly=on",
        "-virtfs local,path=" .. DIR .. "/share,mount_tag=share," ..
            "security_model=none,readonly=on",
        ">" .. DIR .. "/qemu.log 2>&1 &" }, " "))
    for name, path in pairs({ mon = "mon", ser = "ser" }) do
        machine[name .. "_in"] = assert(io.open(DIR .. "/" .. path .. ".in",
            "w"))
        machine[name .. "_out"] = assert(io.open(DIR .. "/" .. path ..
            ".out", "r"))
        machine[name .. "_in"]:setvbuf("no")
    end
end

local function read_until(file, pattern)
    local text = {}
    while true do
        local char = file:read(1)
        if not char then
            machine.stopped = true
            error("the machine stopped; see " .. DIR .. "/kernel.log\n" ..
                table.concat(text))
        end
        text[#text + 1] = char
        local tail = table.concat(text, "", math.max(1, #text - 40))
        if tail:find(pattern) then
            return table.concat(text)
        end
    end
end

local function monitor(command)
    machine.mon_in:write(command, "\n")
    read_until(machine.mon_out, "%(qemu%) $")
end

-- Run a command as root in the machine: its output and exit status.
local function run(command)
    machine.ser_in:write(command, "; echo @@$?@@\n")
    local text = read_until(machine.ser_out, "@@%d+@@")
    local output, status = text:match("^(.-)@@(%d+)@@")
    output = output:gsub("\r", ""):gsub("^%s+", ""):gsub("%s+$", "")
    return output, tonumber(status)
end

local function wait_for(what, command)
    local _, status = run("n=0; until " .. command ..
        " >/dev/null 2>&1; do n=$((n+1)); [ $n -lt 100 ] || break; " ..
        "sleep 0.1; done; [ $n -lt 100 ]")
    if status ~= 0 then
        monitor("screendump " .. DIR .. "/failed.ppm")
        error("waited too long for " .. what .. "\n" ..
            run("journalctl -b --no-pager | tail -n 40; pgrep -a tam-"))
    end
end

local NAMES = { [" "] = "spc", ["\n"] = "ret", ["/"] = "slash",
    ["."] = "dot", ["-"] = "minus", [">"] = "shift-dot",
    [";"] = "semicolon", ["$"] = "shift-4", ["_"] = "shift-minus", ["?"] = "shift-slash" }

local function type_text(text)
    for char in text:gmatch(".") do
        local key = NAMES[char] or char
        if char:match("%u") then
            key = "shift-" .. char:lower()
        end
        monitor("sendkey " .. key .. " 10")
        run("sleep 0.02") -- let the key go up before the next goes down
    end
end

local function screenshot(name)
    local path = DIR .. "/" .. name .. ".ppm"
    monitor("screendump " .. path)
    local data = read(path)
    local width, height, start_at = data:match("^P6%s+(%d+)%s+(%d+)%s+255%s()")
    assert(tonumber(width) == WIDTH and tonumber(height) == HEIGHT,
        name .. ": the display is " .. width .. "x" .. height)
    return data:sub(start_at)
end

local function ours(picture)
    return picture:sub(1, 3) == BACKGROUND and
        picture:sub(-3) ~= "\0\0\0"
end

-- Take pictures until one passes, for up to ten seconds.
local function wait_for_picture(what, name, test)
    for _ = 1, 100 do
        local picture = screenshot(name)
        if test(picture) then
            return picture
        end
        run("sleep 0.1")
    end
    error("waited too long to see " .. what .. " (" .. DIR .. "/" .. name ..
        ".ppm)")
end

-- The checks ------------------------------------------------------------

local function ok(text)
    print("vm: " .. text .. ": ok")
end

local function start_balm(command)
    type_text(command .. "\n")
    wait_for("tam-balm to start", "pgrep -x tam-balm")
    return wait_for_picture("tam-balm's screen", "started", ours)
end

local function expect_text_console(what)
    wait_for(what .. ": tam-balm to end", "! pgrep -x tam-balm")
    wait_for_picture(what .. ": the text console", "text", function(picture)
        return not ours(picture)
    end)
    -- After a crash logind turns the keyboard back on a moment later.
    wait_for(what .. ": the kernel's keyboard",
        "kbd_mode -C /dev/tty1 | grep -qi unicode")
    run("rm -f /tmp/back")
    type_text("touch /tmp/back\n")
    wait_for(what .. ": the login shell to hear the keyboard",
        "test -e /tmp/back")
    ok(what)
end

local function check_all()
    read_until(machine.ser_out, "READY\r?\n")
    wait_for("the login shell", "pgrep -u tam -x bash")
    wait_for("the display driver", "test -e /dev/dri/card0")
    assert(not ours(screenshot("before")), "the console looks like ours")

    start_balm("tam-balm")
    ok("takes the display from the text console")
    local pid = run("pgrep -x tam-balm")

    type_text("echo Typed-OK > /tmp/typed\n")
    wait_for("the typed command", "test -s /tmp/typed")
    assert(run("cat /tmp/typed") == "Typed-OK", "wrong text was typed")
    ok("keys reach the program")

    run("sleep 1") -- the shell's prompt has settled
    local usage = "sed 's/.*) //' /proc/" .. pid ..
        "/stat | cut -d' ' -f12,13; grep ctxt /proc/" .. pid .. "/status"
    local before = run(usage)
    run("sleep 5")
    local after = run(usage)
    assert(before == after, "not idle: " .. before .. " -> " .. after)
    ok("no wake-ups in 5 idle seconds")
    local pss = tonumber((run("awk '/^Pss:/{print $2}' /proc/" .. pid ..
        "/smaps_rollup")))
    print(("vm: tam-balm uses %.1f MB (limit %.1f MB)"):format(pss / 1024,
        MEMORY_LIMIT_KB / 1024))
    assert(pss <= MEMORY_LIMIT_KB, "over the memory limit")

    local picture = screenshot("typed")
    for round = 1, 5 do
        monitor("sendkey ctrl-alt-f2")
        wait_for("VT 2", "test $(fgconsole) = 2")
        wait_for_picture("VT 2", "away", function(p) return not ours(p) end)
        monitor("sendkey ctrl-alt-f1")
        wait_for("VT 1", "test $(fgconsole) = 1")
        wait_for_picture("the same screen after VT switch " .. round, "back",
            function(p) return p == picture end)
    end
    run("rm /tmp/typed")
    type_text("echo again > /tmp/typed\n")
    wait_for("typing after the VT switches", "test -s /tmp/typed")
    ok("five VT switches, with the same picture after each")

    monitor("sendkey meta_l-q")
    expect_text_console("Meta+Q returns to the login shell")

    start_balm("tam-balm")
    run("pkill -KILL -x tam-balm")
    expect_text_console("a crash returns to the login shell")

    start_balm("tam-balm -e sh; echo $? > /tmp/status")
    type_text("exit 7\n")
    expect_text_console("the program's exit returns to the login shell")
    assert(run("cat /tmp/status") == "7", "the exit status was lost")

    start_balm("tam-balm")
    run("pkill -TERM -x tam-balm")
    expect_text_console("SIGTERM returns to the login shell")
end

local kernel = capture("uname -r")
build_image(kernel)
start(kernel)
read_until(machine.mon_out, "%(qemu%) $")
local passed, message = xpcall(check_all, debug.traceback)
if not machine.stopped then
    machine.mon_in:write("quit\n")
end
if not passed then
    io.stderr:write("vm: FAILED: ", tostring(message), "\n")
    os.exit(1)
end
