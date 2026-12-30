-- SPDX-License-Identifier: GPL-3.0-or-later
-- Run tam-balm in a virtual machine: a real kernel, VT, logind session and
-- display, without touching this computer's. The machine boots this
-- computer's kernel and /usr (read-only) with an empty /etc, keeps
-- everything in memory, and has no disk and no network.
--
--   lua tests/vm.lua build/tam-balm one     one display, with pictures
--   lua tests/vm.lua build/tam-balm three   three displays
--   lua tests/vm.lua build/tam-balm cover   the cover, one display
--   lua tests/vm.lua build/tam-balm sleep   sleeping, one display
--
-- Each works in a folder of its own, so all may run at once. Screenshots
-- are left there, such as build/vm-one/.

local BIN = arg[1] or "build/tam-balm"
local MACHINE = arg[2]
assert(MACHINE == "one" or MACHINE == "three" or MACHINE == "cover" or
    MACHINE == "sleep", "usage: lua tests/vm.lua PROGRAM one|three|cover|sleep")
local DIR = "build/vm-" .. MACHINE
local GROW_PROFILE = os.getenv("TAM_BALM_TEST_GROW_PROFILE")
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

local kernel

-- Files for the machine -------------------------------------------------

local function skeleton(root)
    local etc = root .. "/skel/etc"
    sh("mkdir -p " .. etc .. "/pam.d " .. etc .. "/polkit-1/rules.d " ..
        etc .. "/systemd/system/getty@.service.d " .. etc ..
        "/systemd/system/autovt@.service.d " .. etc ..
        "/systemd/system/getty.target.wants " .. etc ..
        "/systemd/system/multi-user.target.wants")
    write(etc .. "/passwd", "root:x:0:0::/root:/usr/bin/bash\n" ..
        "polkitd:x:102:102::/:/usr/bin/nologin\n" ..
        "tam:x:1000:1000::/home/tam:/usr/bin/bash\n")
    write(etc .. "/group", "root:x:0:\ntty:x:5:\npolkitd:x:102:\n" ..
        "wheel:x:998:tam\ntam:x:1000:\n")
    write(etc .. "/shadow", "root::1::::::\npolkitd:!:1::::::\n" ..
        "tam::1::::::\n")
    sh("chmod 600 " .. etc .. "/shadow")
    write(etc .. "/machine-id", ("0123456789abcdef"):rep(2) .. "\n")
    write(etc .. "/hostname", "tam-balm-test\n")
    write(etc .. "/os-release", "ID=test\nPRETTY_NAME=Test\n")
    write(etc .. "/nsswitch.conf", "passwd: files\ngroup: files\n")
    write(etc .. "/shells", "/bin/sh\n/bin/bash\n/usr/bin/sh\n" ..
        "/usr/bin/bash\n/share/tam-clam\n")
    local pam = "auth required pam_permit.so\naccount required " ..
        "pam_permit.so\npassword required pam_permit.so\n" ..
        "session required pam_systemd.so\n"
    write(etc .. "/pam.d/login", pam)
    write(etc .. "/pam.d/systemd-user", pam)
    write(etc .. "/pam.d/other", pam)
    write(etc .. "/pam.d/tam-hide", "auth required pam_exec.so quiet " ..
        "expose_authtok /share/check-pass\naccount required pam_permit.so\n")
    write(etc .. "/pam.d/polkit-1",
        "auth required pam_unix.so\naccount required pam_unix.so\n")
    local units = etc .. "/systemd/system/"
    for _, name in ipairs({ "getty", "autovt" }) do
        write(units .. name .. "@.service.d/autologin.conf",
            -- The checks log in again and again, faster than any person.
            "[Unit]\nStartLimitIntervalSec=0\n" ..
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
    -- Everything but the sleep itself, which /usr over 9p does not survive.
    -- Notes who covered the display.
    sh("mkdir -p " .. units .. "systemd-suspend.service.d")
    write(units .. "systemd-suspend.service.d/test.conf",
        "[Service]\nExecStart=\nExecStart=/bin/sh -c 'pgrep -x tam-hide " ..
        ">> /tmp/slept || echo open >> /tmp/slept'\n")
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
    sh("cp config/at-login.sh tools/login-on.sh tools/login-off.sh " .. DIR ..
        "/share/")
    if GROW_PROFILE then
        local profile = read(GROW_PROFILE)
            :gsub("/usr/lib/tamlinux/current/share/tam%-balm", "/share")
            :gsub("/usr/lib/tamlinux/current/bin/tam%-balm", "/share/tam-balm")
        write(DIR .. "/share/grow-profile", "export PATH=/share:$PATH\n" .. profile)
    end
    sh("cc -O1 -static -o " .. DIR .. "/share/ask-balm tests/vm/ask.c")
    -- tam-hide checks the password "right" here, since PAM lets all logins in.
    local hide = capture("ls ../tam-hide/build/tam-hide 2>/dev/null || " ..
        "command -v tam-hide || true")
    assert(hide ~= "", "tam-hide not found: run make in ../tam-hide")
    sh("cp '" .. hide .. "' " .. DIR .. "/share/tam-hide")
    write(DIR .. "/share/check-pass",
        "#!/bin/bash\n[ \"$(tr -d '\\0')\" = right ]\n")
    sh("chmod 755 " .. DIR .. "/share/check-pass")
    -- The desktop's sleep commands, as tam-twig has them now.
    for _, name in ipairs({ "tam-system-lock", "tam-system-sleep-lock",
        "tam-system-suspend", "tam-suspend-unless-stay-awake" }) do
        sh("cp ../tam-twig/src/commands/" .. name .. "/" .. name .. " " ..
            DIR .. "/share/")
    end
    sh("make -s -C ../tam-twig/src/commands/tam-sleep-watch && cp " ..
        "../tam-twig/src/commands/tam-sleep-watch/build/tam-sleep-watch " ..
        DIR .. "/share/")
    for _, name in ipairs({ "tam-system-reboot", "tam-system-shutdown" }) do
        write(DIR .. "/share/" .. name, "#!/bin/sh\necho " .. name ..
            " >> /tmp/power\n")
    end
    write(DIR .. "/share/tam-hibernation-available", "#!/bin/sh\nexit 1\n")
    sh("chmod 755 " .. DIR .. "/share/tam-*")
    write(DIR .. "/share/tam-desktop", table.concat({
        "#!/bin/sh",
        "cat /proc/self/status > /tmp/desktop-status",
        "mode=$(cat /tmp/desktop-mode 2>/dev/null || echo ok)",
        "tty0=$(readlink /proc/$$/fd/0 2>/dev/null)",
        "tty1=$(readlink /proc/$$/fd/1 2>/dev/null)",
        "tty2=$(readlink /proc/$$/fd/2 2>/dev/null)",
        "pgrp=$(ps -o pgrp= -p $$ | tr -d ' ')",
        "tpgid=$(ps -o tpgid= -p $$ | tr -d ' ')",
        "sigign=$(awk '/^SigIgn:/{print $2}' /tmp/desktop-status)",
        "sigblk=$(awk '/^SigBlk:/{print $2}' /tmp/desktop-status)",
        "bad=''",
        "[ \"$tty0\" = /dev/tty1 ] || bad=\"${bad}tty0=$tty0 \"",
        "[ \"$tty1\" = /dev/tty1 ] || bad=\"${bad}tty1=$tty1 \"",
        "[ \"$tty2\" = /dev/tty1 ] || bad=\"${bad}tty2=$tty2 \"",
        "[ -n \"$pgrp\" ] && [ \"$pgrp\" = \"$tpgid\" ] || bad=\"${bad}pgrp=$pgrp,tpgid=$tpgid \"",
        "[ -z \"${TAM_BALM_SOCKET+x}\" ] || bad=\"${bad}sock=$TAM_BALM_SOCKET \"",
        "[ -n \"$TAM_BALM_REPORT_FD\" ] || bad=\"${bad}no-report-fd \"",
        "awk -v ign=\"$sigign\" -v blk=\"$sigblk\" 'BEGIN {",
        "  if (and(strtonum(\"0x\" ign), 0x1000) != 0) exit 1;",
        "  if (and(strtonum(\"0x\" blk), 0x4007) != 0) exit 2;",
        "}' || bad=\"${bad}sig(ign=$sigign,blk=$sigblk) \"",
        "[ -z \"$bad\" ] || printf '%s\\n' \"$bad\" > /tmp/desktop-check-err",
        "case \"$mode\" in",
        "  ok) exit 0 ;;",
        "  wait)",
        "    : > /tmp/desktop-running",
        "    while [ ! -e /tmp/desktop-done ]; do sleep 0.05; done",
        "    exit 0 ;;",
        "  second)",
        "    tam-balm",
        "    exit $? ;;",
        "  report)",
        "    printf 'simulated desktop refusal\\n' >&\"$TAM_BALM_REPORT_FD\"",
        "    exit 1 ;;",
        "  fail) exit 5 ;;",
        "  signal)",
        "    kill -s INT -- \"-$pgrp\"",
        "    sleep 1 ;;",
        "  term)",
        "    trap ': > /tmp/desktop-got-term; exit 0' TERM",
        "    : > /tmp/desktop-running",
        "    while true; do sleep 0.05; done ;;",
        "esac",
    }, "\n") .. "\n")
    sh("chmod 755 " .. DIR .. "/share/tam-desktop")
    local clam = capture("command -v tam-clam || true")
    if clam ~= "" then
        sh("cp '" .. clam .. "' " .. DIR .. "/share/tam-clam")
    end
    local pk = capture("command -v tam-pkexec || true")
    if pk == "" then
        for _, cand in ipairs({ "/usr/bin/tamlinux/tam-pkexec",
            "../tam-stem/src/commands/tam-pkexec/tam-pkexec" }) do
            if os.execute("test -x '" .. cand .. "'") then
                pk = cand
                break
            end
        end
    end
    assert(pk ~= "", "tam-pkexec not found")
    sh("cp '" .. pk .. "' " .. DIR .. "/share/tam-pkexec && chmod 755 " ..
        DIR .. "/share/tam-pkexec")
    local stem_dir = "../tam-stem/src/desktop/session"
    if os.execute("test -f '" .. stem_dir .. "/console.lua'") then
        local rdir = DIR .. "/share/real-desktop"
        sh("mkdir -p " .. rdir .. "/bin " .. rdir ..
            "/share/tamlinux/session " .. rdir .. "/share/tamlinux/lua")
        sh("cp '" .. stem_dir .. "/desktop' " .. rdir ..
            "/bin/tam-desktop && chmod 755 " .. rdir .. "/bin/tam-desktop")
        sh("cp '" .. stem_dir .. "/console.lua' " .. rdir ..
            "/share/tamlinux/session/console.lua && chmod 755 " .. rdir ..
            "/share/tamlinux/session/console.lua")
        if os.execute("test -d ../libtam/lua/tam") then
            sh("cp -r ../libtam/lua/tam " .. rdir .. "/share/tamlinux/lua/")
        end
        write(rdir .. "/bin/tam-pane-session", table.concat({
            "#!/bin/sh",
            "bad=''",
            "[ -z \"${TAM_BALM_SOCKET+x}\" ] || bad=\"${bad}sock=$TAM_BALM_SOCKET \"",
            "[ -z \"${TAM_BALM_REPORT_FD+x}\" ] || bad=\"${bad}report=$TAM_BALM_REPORT_FD \"",
            "[ \"$XDG_VTNR\" = \"1\" ] || bad=\"${bad}vtnr=$XDG_VTNR \"",
            "[ -n \"$XDG_SEAT\" ] || bad=\"${bad}no-seat \"",
            "[ -z \"$bad\" ] || printf '%s\\n' \"$bad\" > /tmp/real-session-err",
            ": > /tmp/real-session-ran",
            "mode=$(cat /tmp/real-session-mode 2>/dev/null || echo ok)",
            "case \"$mode\" in",
            "  ok) exit 0 ;;",
            "  fail) exit 7 ;;",
            "esac",
        }, "\n") .. "\n")
        sh("chmod 755 " .. rdir .. "/bin/tam-pane-session")
        write(DIR .. "/share/balm-real.sh",
            "#!/bin/sh\nPATH=/share/real-desktop/bin:/share:/usr/bin exec tam-balm \"$@\"\n")
    end
    sh("cd " .. root .. " && find . | cpio -o -H newc -R 0:0 --quiet " ..
        "> ../initrd")
end

-- Talking to the machine ------------------------------------------------

local machine

local ONE = {
    device = "-device VGA,edid=on,vgamem_mb=64,xres=" .. WIDTH .. ",yres=" ..
        HEIGHT,
}
-- No display of QEMU's: the kernel's virtual one (vkms) is given three.
local THREE = { device = "-vga none" }

local function start(kernel, displays)
    machine = {}
    sh("cd " .. DIR .. " && rm -f mon.in mon.out ser.in ser.out && " ..
        "mkfifo mon.in mon.out ser.in ser.out")
    sh(table.concat({ "timeout 420 qemu-system-x86_64 -enable-kvm -cpu host",
        -- Without VMware's mouse port the mouse is one with a wheel.
        "-machine pc,vmport=off",
        "-m 1024 -smp 2 -nodefaults -no-reboot -display none -nic none",
        displays.device,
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
    return read_until(machine.mon_out, "%(qemu%) $")
end

-- Run a command as root in the machine: its output and exit status.
local function run(command)
    machine.ser_in:write(command, "; echo @@$?@@\n")
    local text = read_until(machine.ser_out, "@@%d+@@")
    local output, status = text:match("^(.-)@@(%d+)@@")
    output = output:gsub("\r", ""):gsub("^%s+", ""):gsub("%s+$", "")
    return output, tonumber(status)
end

local function wait_for(what, command, attempts)
    local limit = attempts or 100
    local _, status = run("n=0; until " .. command ..
        " >/dev/null 2>&1; do n=$((n+1)); [ $n -lt " .. limit .. " ] || break; " ..
        "sleep 0.1; done; [ $n -lt " .. limit .. " ]")
    if status ~= 0 then
        monitor("screendump " .. DIR .. "/failed.ppm")
        error("waited too long for " .. what .. "\n" ..
            run("journalctl -b --no-pager | tail -n 40; pgrep -a tam-"))
    end
end

local NAMES = { [" "] = "spc", ["\n"] = "ret", ["/"] = "slash",
    ["."] = "dot", ["-"] = "minus", [">"] = "shift-dot",
    [";"] = "semicolon", ["$"] = "shift-4", ["_"] = "shift-minus", ["?"] = "shift-slash",
    ["'"] = "apostrophe", ["|"] = "shift-backslash",
    ["&"] = "shift-7" }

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

-- A picture that has stopped changing.
local function settled(name)
    local last
    return wait_for_picture("a still screen", name, function(picture)
        local same = picture == last
        last = picture
        run("sleep 0.3")
        return same
    end)
end

local function key(name)
    monitor("sendkey " .. name .. " 10")
    run("sleep 0.2")
end

-- The checks ------------------------------------------------------------

local function ok(text)
    print("vm " .. MACHINE .. ": " .. text .. ": ok")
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

-- Log out of tty1 and in again, and wait for the new login's Bash.
local function log_in_again(what)
    local shell = run("pgrep -o -t tty1 -u tam -x bash")
    assert(shell:match("^%d+$"), "not one login shell: " .. shell)
    type_text("exit\n")
    wait_for(what, "p=$(pgrep -o -t tty1 -u tam -x bash) && " ..
        "[ $p != " .. shell .. " ]")
end

-- A login that stays in Bash, which answers.
local function expect_bash(what)
    run("sleep 1; rm -f /tmp/back")
    local _, status = run("pgrep -x tam-balm")
    assert(status ~= 0, what .. ": tam-balm is running")
    type_text("touch /tmp/back\n")
    wait_for(what .. ": Bash to answer", "test -e /tmp/back")
    ok(what)
end

local function check_default_login()
    run("cp /share/grow-profile /etc/profile")
    log_in_again("an ordinary console login with the Grow profile")
    wait_for("the default tam-clam", "pgrep -x tam-clam")
    wait_for_picture("the default tam-balm", "default-login", ours)
    run("rm -f /tmp/default-prompt")
    type_text("touch /tmp/default-prompt\n")
    wait_for("tam-clam to answer", "test -e /tmp/default-prompt")
    monitor("sendkey meta_l-q")
    expect_text_console("closing the default console returns to the login shell")

    local config = "/home/tam/.config/tam-balm"
    local _, st = run("mkdir -p " .. config ..
        " && touch " .. config .. "/no-autostart && chown -R tam:tam /home/tam/.config")
    assert(st == 0, "failed to create no-autostart")
    log_in_again("a login after opting out")
    expect_bash("an opted-out console login stays in Bash")
    run("rm " .. config .. "/no-autostart /etc/profile")
    log_in_again("a login after removing the default profile")
    expect_bash("without the Grow profile console login stays in Bash")
end

-- However tam-balm fails at login, there is a Bash that answers.
local function check_failures(home)
    local mark = "/run/user/1000/tam-balm.login"
    local profile = home .. ".bash_profile"
    run("cp -p " .. profile .. " /tmp/profile-on")
    -- The test's PATH line comes before ours, so change what is found.
    local function path(dirs)
        run("sed -i 's|^PATH=.*|PATH=" .. dirs .. "|' " .. profile)
    end

    path("/usr/bin:/nowhere")
    run("test ! -e /usr/bin/tam-balm")
    log_in_again("a login without tam-balm")
    expect_bash("tam-balm missing: Bash")

    run("mkdir -p /tmp/broken && printf '#!/bin/sh\\nexit 1\\n' " ..
        ">/tmp/broken/tam-balm && chmod 755 /tmp/broken/tam-balm")
    run("ln -s /share/tam-clam /tmp/broken/tam-clam")
    path("/tmp/broken:/usr/bin")
    log_in_again("a login with a tam-balm that fails")
    wait_for("the mark", "test -e " .. mark)
    expect_bash("tam-balm failing at once: Bash")
    run("cp -p /tmp/profile-on " .. profile)
    run("rm " .. mark)

    log_in_again("a login in tam-balm")
    wait_for("tam-balm to start at login", "pgrep -x tam-balm")
    wait_for_picture("tam-balm at login", "at-login", ours)
    run("pkill -KILL -x tam-balm")
    expect_text_console("tam-balm killed at login: Bash")
    wait_for("the mark after a crash", "test -e " .. mark)
    run("rm " .. mark)

    log_in_again("a login in tam-balm")
    wait_for("tam-balm to start at login", "pgrep -x tam-balm")
    wait_for_picture("tam-balm at login", "at-login", ours)
    local pid = run("pgrep -x tam-balm")
    run("kill -STOP " .. pid)
    run("chvt 3")
    wait_for("VT 3 from a stopped tam-balm", "test $(fgconsole) = 3")
    wait_for("a login on VT 3", "pgrep -t tty3 -u tam -x bash")
    wait_for("the reason on VT 3", "grep -q 'did not end cleanly' /dev/vcs3")
    run("rm -f /tmp/second")
    type_text("touch /tmp/second\n")
    wait_for("Bash on VT 3 to answer", "test -e /tmp/second")
    ok("tam-balm stopped and left: Bash on another VT, with the reason")
    type_text("exit\n")
    run("chvt 1")
    wait_for("the monitor to stop the hung console", "! pgrep -x tam-balm", 350)
    expect_text_console("the stopped console returns to Bash without SysRq or SSH")
    wait_for("the reason on VT 1", "grep -q 'console stopped responding' /dev/vcs1")
    run("rm " .. mark)
end

-- Turned on by login-on.sh, a new login is in tam-balm.
local function check_login()
    local home = "/home/tam/"
    local share = home .. ".local/share/tam-balm"
    run("su tam -c 'mkdir -p " .. share .. " && cp /share/at-login.sh " ..
        share .. "' && cp " .. home .. ".bash_profile /tmp/profile-was")
    type_text("sh /share/login-on.sh\n")
    wait_for("the login line", "grep -q tam-balm " .. home .. ".bash_profile")
    type_text("exit\n")
    wait_for("tam-balm to start at login", "pgrep -x tam-balm")
    wait_for_picture("tam-balm at login", "at-login", ours)
    ok("a login is in tam-balm once turned on")
    monitor("sendkey meta_l-q")
    expect_text_console("closing the last terminal leaves a Bash that answers")
    check_failures(home)
    type_text("sh /share/login-off.sh\n")
    local same = "cmp -s /tmp/profile-was " .. home .. ".bash_profile"
    wait_for("the profile as it was", same)
    log_in_again("a new login")
    run("sleep 1")
    local _, status = run("pgrep -x tam-balm")
    assert(status ~= 0, "tam-balm started after login-off")
    ok("after login-off a login is only Bash")
end

-- How many of the card's controllers are showing a picture.
local function wait_for_lit(count, what)
    wait_for(what, "test $(grep -c 'active=1' /sys/kernel/debug/dri/0/state)" ..
        " = " .. count)
end

local function blank_after(seconds, suspend)
    run("mkdir -p /home/tam/.config/tamlinux && printf '[idle]\\n" ..
        "blank_after = " .. seconds .. "\\nsuspend_after = " ..
        (suspend or 0) .. "\\n' > /home/tam/.config/tamlinux/idle.ini")
end

-- The status line's clock wakes tam-balm each minute: keep clear of that.
local function away_from_the_minute()
    run("s=$(date +%-S); [ $s -lt 52 ] || sleep $((61 - s))")
end

local function holds(pid, what)
    return "ls -l /proc/" .. pid .. "/fd | grep -q " .. what
end

local function balm_sock(pid)
    return "/run/user/1000/tam-balm/balm-" .. pid .. ".sock"
end

-- Run one socket handoff in "mode" synchronously as user tam, returning the
-- reply line.
local function ask_handoff(pid, mode)
    run("rm -f /tmp/desktop-check-err /tmp/reply && printf '%s\\n' '" ..
        mode .. "' > /tmp/desktop-mode")
    run("su -s /bin/sh tam -c \"ask-balm '" .. balm_sock(pid) ..
        "'\" > /tmp/reply")
    local err = run("cat /tmp/desktop-check-err 2>/dev/null || true")
    assert(err == "", "stand-in tam-desktop check failed: " .. err)
    return run("cat /tmp/reply")
end

-- Start a handoff in "wait" mode in the background so the test can act while
-- tam-balm has given up the seat.
local function start_wait_handoff(pid)
    run("rm -f /tmp/desktop-check-err /tmp/desktop-running /tmp/desktop-done " ..
        "/tmp/reply && echo wait > /tmp/desktop-mode")
    run("(su -s /bin/sh tam -c \"ask-balm '" .. balm_sock(pid) ..
        "'\" > /tmp/reply </dev/null 2>&1 &)")
    wait_for("stand-in tam-desktop to start", "test -e /tmp/desktop-running")
    wait_for("tam-balm to let go", "! " .. holds(pid, "'/dev/dri\\|/dev/input'"))
end

local function finish_wait_handoff(pid)
    run("touch /tmp/desktop-done")
    wait_for("tam-balm to take over again", holds(pid, "/dev/input/event"))
    wait_for("the handoff reply", "test -s /tmp/reply")
    local err = run("cat /tmp/desktop-check-err 2>/dev/null || true")
    assert(err == "", "stand-in tam-desktop check failed: " .. err)
    return run("cat /tmp/reply")
end

local function files_and_memory(pid)
    local files = run("ls /proc/" .. pid .. "/fd | wc -l")
    local pss = run("awk '/^Pss:/{print $2}' /proc/" .. pid ..
        "/smaps_rollup")
    return tonumber(files), tonumber(pss)
end

local function check_pkexec()
    local _, status = run("echo 'tam:balmtest' | chpasswd -c SHA512")
    assert(status == 0, "could not set tam's password")
    _, status = run("systemctl start polkit")
    assert(status == 0, "polkit failed to start: " ..
        run("journalctl -u polkit --no-pager | tail -n 20"))
    wait_for("polkit-agent-helper.socket",
        "systemctl is-active polkit-agent-helper.socket")

    start_balm("tam-balm")

    -- Right password with tam-pkexec runs the command as root.
    run("rm -f /tmp/pk-uid /tmp/pk-ok-rc /tmp/pk-ok-err")
    type_text("tam-pkexec /usr/bin/sh -c 'id -u > /tmp/pk-uid' " ..
        "2>/tmp/pk-ok-err; echo $? > /tmp/pk-ok-rc\n")
    wait_for("tam-pkexec password prompt", "pgrep -f polkit-agent-helper-1")
    run("sleep 0.2")
    type_text("balmtest\n")
    wait_for("tam-pkexec to finish", "test -s /tmp/pk-ok-rc")
    local ok_rc = run("cat /tmp/pk-ok-rc")
    assert(ok_rc == "0", "tam-pkexec failed (rc=" .. ok_rc .. "): " ..
        run("cat /tmp/pk-ok-err 2>/dev/null || true"))
    assert(run("cat /tmp/pk-uid") == "0",
        "tam-pkexec did not run as root: " .. run("cat /tmp/pk-uid"))
    wait_for("pkttyagent to exit", "! pgrep -x pkttyagent")
    ok("tam-pkexec runs a command as root with the right password")

    -- Wrong password with tam-pkexec is refused.
    run("rm -f /tmp/pk-bad-ran /tmp/pk-bad-rc /tmp/pk-bad-err")
    type_text("tam-pkexec /usr/bin/sh -c 'touch /tmp/pk-bad-ran' " ..
        "2>/tmp/pk-bad-err; echo $? > /tmp/pk-bad-rc\n")
    wait_for("tam-pkexec prompt for wrong password",
        "pgrep -f polkit-agent-helper-1")
    run("sleep 0.2")
    type_text("wrongpass\n")
    wait_for("tam-pkexec refusal", "test -s /tmp/pk-bad-rc")
    local bad_rc = run("cat /tmp/pk-bad-rc")
    assert(bad_rc ~= "0", "tam-pkexec accepted a wrong password")
    assert(select(2, run("test ! -e /tmp/pk-bad-ran")) == 0,
        "command ran despite wrong password")
    wait_for("pkttyagent to exit after refusal", "! pgrep -x pkttyagent")
    ok("tam-pkexec refuses a wrong password (rc=" .. bad_rc .. ")")

    -- Plain pkexec with the right password fails here as on a text console
    -- (polkit 128 refuses its root-owned text prompt).
    run("rm -f /tmp/pk-plain-uid /tmp/pk-plain-rc /tmp/pk-plain-err")
    type_text("pkexec /usr/bin/sh -c 'id -u > /tmp/pk-plain-uid' " ..
        "2>/tmp/pk-plain-err; echo $? > /tmp/pk-plain-rc\n")
    wait_for("plain pkexec prompt", "pgrep -f polkit-agent-helper-1")
    run("sleep 0.2")
    type_text("balmtest\n")
    wait_for("plain pkexec to finish", "test -s /tmp/pk-plain-rc")
    local plain_rc = run("cat /tmp/pk-plain-rc")
    assert(plain_rc ~= "0", "plain pkexec unexpectedly succeeded")
    assert(select(2, run("test ! -e /tmp/pk-plain-uid")) == 0,
        "plain pkexec ran the command despite refusal")
    ok("plain pkexec is refused as on a text console (rc=" .. plain_rc .. ")")

    run("pkill -TERM -x tam-balm")
    expect_text_console("after pkexec checks, returns to the login shell")
end

local function check_handoff()
    write(DIR .. "/share/later.sh", "clear\n" ..
        "until test -e /tmp/go; do sleep 0.1; done\n" ..
        "echo written meanwhile\ntouch /tmp/said\n")
    start_balm("tam-balm")
    local pid = run("pgrep -x tam-balm")

    -- Verify TAM_BALM_SOCKET is set in the terminal and has mode 0600.
    run("rm -f /tmp/sock")
    type_text("echo $TAM_BALM_SOCKET > /tmp/sock\n")
    wait_for("TAM_BALM_SOCKET", "test -s /tmp/sock")
    assert(run("cat /tmp/sock") == balm_sock(pid),
        "unexpected TAM_BALM_SOCKET: " .. run("cat /tmp/sock"))
    assert(run("stat -c %a " .. balm_sock(pid)) == "600",
        "socket permissions are not 0600")
    ok("TAM_BALM_SOCKET is set in the terminal with mode 0600")

    -- Trigger a handoff from inside the terminal via TAM_BALM_SOCKET.
    run("rm -f /tmp/desktop-check-err /tmp/term-reply && echo ok > /tmp/desktop-mode")
    type_text("ask-balm > /tmp/term-reply\n")
    wait_for("terminal handoff reply", "test -s /tmp/term-reply")
    assert(run("cat /tmp/term-reply") == "ok",
        "terminal handoff failed: " .. run("cat /tmp/term-reply"))
    local check_err = run("cat /tmp/desktop-check-err 2>/dev/null || true")
    assert(check_err == "", "tam-desktop check failed: " .. check_err)
    ok("a terminal can ask for the desktop over TAM_BALM_SOCKET")

    run("rm -f /tmp/go /tmp/said")
    type_text("sh /share/later.sh\n")
    local waiting = settled("waiting")
    local shells_before = run("pgrep -x -P " .. pid .. " tam-clam")

    -- While tam-desktop runs, the text console is back and shells keep writing.
    start_wait_handoff(pid)
    wait_for_picture("the text console", "text", function(picture)
        return not ours(picture)
    end)
    wait_for("the kernel's keyboard",
        "kbd_mode -C /dev/tty1 | grep -qi unicode")
    run("touch /tmp/go")
    wait_for("the program to write", "test -e /tmp/said")
    assert(finish_wait_handoff(pid) == "ok", "wait handoff did not reply ok")
    local back = settled("back")
    assert(ours(back) and back ~= waiting,
        "what was written meanwhile is not shown")
    assert(run("pgrep -x -P " .. pid .. " tam-clam") == shells_before, "the shells changed")
    ok("a handoff gives the console back and returns to the same shell")

    -- From the Go menu, the key that chooses it is still being delivered.
    run("rm -f /tmp/desktop-check-err /tmp/desktop-running /tmp/desktop-done " ..
        "&& echo wait > /tmp/desktop-mode")
    key("meta_l-spc")
    key("ret")
    wait_for("the Go menu's tam-desktop", "test -e /tmp/desktop-running")
    wait_for("tam-balm to let go", "! " .. holds(pid, "'/dev/dri\\|/dev/input'"))
    run("touch /tmp/desktop-done")
    wait_for("tam-balm to take over again", holds(pid, "/dev/input/event"))
    assert(run("pgrep -x tam-balm") == pid, "the Go menu's desktop ended it")
    assert(run("pgrep -x -P " .. pid .. " tam-clam") == shells_before, "the shells changed")
    ok("the Go menu starts the desktop from the keyboard")

    -- Stand-in tam-desktop takes the session by running a second tam-balm.
    run("rm -f /tmp/desktop-check-err /tmp/reply && echo second > /tmp/desktop-mode")
    run("(su -s /bin/sh tam -c \"ask-balm '" .. balm_sock(pid) ..
        "'\" > /tmp/reply </dev/null 2>&1 &)")
    wait_for("a second tam-balm", "test $(pgrep -c -x tam-balm) = 2")
    wait_for_picture("the second one's screen", "second", ours)
    key("meta_l-q")
    wait_for("the second one to end", "test $(pgrep -c -x tam-balm) = 1")
    wait_for("tam-balm to take over again", holds(pid, "/dev/input/event"))
    wait_for("second reply", "test -s /tmp/reply")
    assert(run("cat /tmp/reply") == "ok", "second tam-balm handoff failed")
    ok("tam-desktop can take the session with a second tam-balm")

    -- Error via TAM_BALM_REPORT_FD, unreported exit status, and signal exit.
    local rep = ask_handoff(pid, "report")
    assert(rep == "error simulated desktop refusal",
        "wrong reported error: " .. rep)
    local fail_rep = ask_handoff(pid, "fail")
    assert(fail_rep:find("status 5", 1, true),
        "wrong exit status error: " .. fail_rep)
    local sig_rep = ask_handoff(pid, "signal")
    assert(sig_rep:find("signal 2", 1, true),
        "wrong signal error: " .. sig_rep)
    assert(run("pgrep -x tam-balm") == pid,
        "SIGINT to process group killed tam-balm")
    ok("errors, exit status and signals are reported back")

    local led = "cat /sys/class/leds/*capslock/brightness | grep -qx 1"
    key("caps_lock")
    wait_for("the Caps Lock light", led)
    assert(ask_handoff(pid, "ok") == "ok")
    wait_for("the Caps Lock light after a handoff", led)
    key("caps_lock")
    ok("Caps Lock keeps its light")

    -- Returning while another VT is in front waits for VT 1.
    start_wait_handoff(pid)
    wait_for("the kernel's keyboard",
        "kbd_mode -C /dev/tty1 | grep -qi unicode")
    monitor("sendkey ctrl-alt-f2")
    wait_for("VT 2", "test $(fgconsole) = 2")
    run("touch /tmp/desktop-done")
    wait_for("the handoff reply on VT 2", "test -s /tmp/reply")
    assert(run("cat /tmp/reply") == "ok")
    run("sleep 1")
    assert(run("pgrep -x tam-balm") == pid, "ended on another VT")
    assert(select(2, run(holds(pid, "/dev/input"))) ~= 0,
        "took the keyboard from another VT")
    monitor("sendkey ctrl-alt-f1")
    wait_for("tam-balm to take over", holds(pid, "/dev/input/event"))
    assert(settled("returned") == back, "not the same picture")
    ok("ending while on another VT waits for its own")

    assert(ask_handoff(pid, "ok") == "ok")
    local files, pss = files_and_memory(pid)
    for _ = 1, 20 do
        assert(ask_handoff(pid, "ok") == "ok")
    end
    local files_after, pss_after = files_and_memory(pid)
    print(("vm %s: 20 handoffs: %d to %d files, %d to %d kB"):format(MACHINE,
        files, files_after, pss, pss_after))
    assert(files_after == files, "a handoff leaks files")
    assert(pss_after - pss < 256, "a handoff leaks memory")
    ok("twenty handoffs leave as many files open, and as much memory")

    run("sleep 1")
    local usage = "sed 's/.*) //' /proc/" .. pid ..
        "/stat | cut -d' ' -f12,13; grep ctxt /proc/" .. pid .. "/status"
    away_from_the_minute()
    local before = run(usage)
    run("sleep 5")
    assert(before == run(usage), "not idle after handoffs")
    ok("and no wake-ups afterwards")

    -- SIGTERM while tam-desktop runs forwards SIGTERM, waits, then ends.
    run("rm -f /tmp/desktop-running /tmp/desktop-got-term /tmp/reply && " ..
        "echo term > /tmp/desktop-mode")
    run("(su -s /bin/sh tam -c \"ask-balm '" .. balm_sock(pid) ..
        "'\" > /tmp/reply </dev/null 2>&1 &)")
    wait_for("term-mode tam-desktop to start", "test -e /tmp/desktop-running")
    run("kill -TERM " .. pid)
    expect_text_console("SIGTERM forwards to tam-desktop and returns to login")
    assert(select(2, run("test -e /tmp/desktop-got-term")) == 0,
        "tam-desktop did not receive SIGTERM")

    -- End-to-end handoff with the real tam-desktop and a stand-in tam-pane-session.
    if select(2, run("test -x /share/real-desktop/bin/tam-desktop")) == 0 then
        start_balm("sh /share/balm-real.sh")

        run("rm -f /tmp/real-session-ran /tmp/real-session-err " ..
            "/tmp/real-rc /tmp/real-err && echo ok > /tmp/real-session-mode")
        type_text("tam-desktop 2>/tmp/real-err; echo $? > /tmp/real-rc\n")
        wait_for("real tam-desktop to finish", "test -s /tmp/real-rc")
        local rrc = run("cat /tmp/real-rc")
        assert(rrc == "0", "real tam-desktop failed (rc=" .. rrc .. "): " ..
            run("cat /tmp/real-err 2>/dev/null || true"))
        assert(select(2, run("test -e /tmp/real-session-ran")) == 0,
            "stand-in tam-pane-session did not run")
        local serr = run("cat /tmp/real-session-err 2>/dev/null || true")
        assert(serr == "", "stand-in tam-pane-session env check failed: " .. serr)
        ok("real tam-desktop hands off to stand-in tam-pane-session and returns")

        -- Refusal on VT is relayed via TAM_BALM_REPORT_FD back to the terminal.
        run("rm -f /tmp/real-refuse-rc /tmp/real-refuse-err && " ..
            "cp /usr/bin/sleep /tmp/tam-pane && chmod 755 /tmp/tam-pane && " ..
            "(su -s /bin/sh tam -c '/tmp/tam-pane 60 </dev/null >/dev/null 2>&1 &')")
        wait_for("dummy tam-pane process", "pgrep -u tam -x tam-pane")
        type_text("tam-desktop 2>/tmp/real-refuse-err; echo $? > /tmp/real-refuse-rc\n")
        wait_for("real tam-desktop refusal", "test -s /tmp/real-refuse-rc")
        local ref_rc = run("cat /tmp/real-refuse-rc")
        local ref_err = run("cat /tmp/real-refuse-err 2>/dev/null || true")
        run("pkill -x tam-pane || true; rm -f /tmp/tam-pane")
        wait_for("dummy tam-pane to stop", "! pgrep -u tam -x tam-pane")
        assert(ref_rc == "1", "real tam-desktop did not exit 1 on refusal: " .. ref_rc)
        assert(ref_err:find("a graphical session is active or still stopping", 1, true),
            "unexpected real tam-desktop refusal: " .. ref_err)
        ok("real tam-desktop reports refusals back via TAM_BALM_REPORT_FD")

        -- Non-zero session exit status is reported back.
        run("rm -f /tmp/real-fail-rc /tmp/real-fail-err && echo fail > /tmp/real-session-mode")
        type_text("tam-desktop 2>/tmp/real-fail-err; echo $? > /tmp/real-fail-rc\n")
        wait_for("real tam-desktop failure", "test -s /tmp/real-fail-rc")
        local fail_rc = run("cat /tmp/real-fail-rc")
        local fail_err = run("cat /tmp/real-fail-err 2>/dev/null || true")
        assert(fail_rc == "1", "real tam-desktop did not exit 1 on failure: " .. fail_rc)
        assert(fail_err:find("status 7", 1, true),
            "unexpected real tam-desktop failure: " .. fail_err)
        ok("real tam-desktop reports session exit status back")

        run("pkill -TERM -x tam-balm")
        expect_text_console("real tam-desktop checks return to login")
    end
end

local function save_macros(word)
    local folder = "/home/tam/.config/tamlinux"
    run("mkdir -p " .. folder .. " && printf '%s\\n' 'version 1' " ..
        "'action one' '  context editor' '  chord Meta+Alt+c' " ..
        "'  text echo " .. word .. " >> /tmp/macro' 'end' " ..
        "'action two' '  context editor' '  chord Meta+Alt+slash' " ..
        "'  text <<END' 'echo a >> /tmp/lines' 'echo b >> /tmp/lines' " ..
        "'END' 'end' > " .. folder .. "/new && chown -R tam:tam " ..
        "/home/tam/.config && mv " .. folder .. "/new " .. folder ..
        "/actions")
end

-- A macro's text waits at tam-clam's prompt until Enter, and arrives once.
local function cover_pid()
    wait_for("tam-hide", "pgrep -x tam-hide")
    return run("pgrep -o -x tam-hide")
end

local function unlock()
    type_text("right\n")
    wait_for("tam-hide to end", "! pgrep -x tam-hide")
end

-- Every way to sleep covers the display first, and waking lights it.
local function check_sleep()
    read_until(machine.ser_out, "READY\r?\n")
    wait_for("the login shell", "pgrep -u tam -x bash")
    wait_for("the display driver", "test -e /dev/dri/card0")
    local function sleeps() -- who covered it each time: a pid, or "open"
        return run("cat /tmp/slept 2>/dev/null || true")
    end
    local function woke_covered(what)
        wait_for(what .. ": the computer to sleep", "test -s /tmp/slept")
        assert(sleeps():match("^%d+$"), what .. ": slept uncovered: " ..
            sleeps())
        key("shift") -- when idle, it had blanked
        wait_for_lit(1, what .. ": the display to come back")
        run("rm /tmp/slept")
        unlock()
    end
    start_balm("tam-balm")
    wait_for("tam-sleep-watch to hold sleep back",
        "systemd-inhibit --list | grep -q tam-sleep")
    run("systemctl suspend")
    woke_covered("the lid or power key")
    ok("a sleep nobody asked us for waits until the display is covered")

    type_text("tam-system-lock; echo $? > /tmp/locked\n")
    wait_for("tam-system-lock", "[ \"$(cat /tmp/locked)\" = 0 ]")
    unlock()
    ok("tam-system-lock in a terminal covers it")

    key("meta_l-spc")
    key("end")
    for _ = 1, 4 do -- Quit, Shut Down, Restart, Suspend, Lock
        key("up")
    end
    key("ret")
    cover_pid()
    unlock()
    key("meta_l-spc")
    key("end")
    for _ = 1, 3 do
        key("up")
    end
    key("ret")
    woke_covered("Suspend in the Go menu")
    key("meta_l-spc")
    key("end")
    key("up")
    key("ret")
    key("n") -- not now
    key("meta_l-spc")
    key("end")
    key("up")
    key("up")
    key("ret")
    key("ret")
    wait_for("Restart", "test -s /tmp/power")
    assert(run("cat /tmp/power") == "tam-system-reboot", "not just Restart")
    ok("Lock, Suspend, Restart and Shut Down work from the Go menu")

    run("pkill -TERM -x tam-balm")
    expect_text_console("the sleep watch ends with it")
    assert(run("pgrep -x tam-sleep-watch || true") == "", "it stays")
    run("mkdir -p /home/tam/.local/state/tamlinux && " ..
        "touch /home/tam/.local/state/tamlinux/stay-awake")
    blank_after(2, 4)
    start_balm("tam-balm")
    wait_for_lit(0, "the display to blank")
    run("sleep 5")
    assert(sleeps() == "", "slept although Stay Awake is on")
    run("rm /home/tam/.local/state/tamlinux/stay-awake")
    monitor("mouse_move 30 30")
    wait_for_lit(1, "the mouse to wake it")
    woke_covered("idle")
    ok("it suspends when idle, but not with Stay Awake on")
    run("rm /home/tam/.config/tamlinux/idle.ini; pkill -TERM -x tam-balm")
    expect_text_console("and returns to the login shell")
end

-- The cover: only the password takes it away, and nothing locks us out.
local function check_cover()
    read_until(machine.ser_out, "READY\r?\n")
    wait_for("the login shell", "pgrep -u tam -x bash")
    wait_for("the display driver", "test -e /dev/dri/card0")
    start_balm("tam-balm")
    type_text("clear\n")
    local open = settled("open")
    local balm = run("pgrep -x tam-balm")

    key("meta_l-ctrl-l")
    local first = cover_pid()
    local covered = settled("covered")
    assert(ours(covered) and covered ~= open, "nothing covers the display")
    run("rm -f /tmp/leak")
    type_text("touch /tmp/leak\n")
    wait_for_picture("a wrong password refused", "refused", function(picture)
        local r, g, b = 0, 0, 0
        for at = 1, #picture, 3 do -- look for the red of "Incorrect"
            r, g, b = picture:byte(at, at + 2)
            if r > 200 and g < 140 and b < 170 then
                return true
            end
        end
        return false
    end)
    assert(run("pgrep -x tam-hide") == first, "it gave up")
    assert(run("ls /tmp/leak 2>/dev/null || true") == "", "a key got through")
    key("meta_l-q")
    key("meta_l-spc")
    key("meta_l-2")
    wait_for_picture("the empty cover again", "still", function(picture)
        return picture == covered -- "Incorrect" goes away by itself
    end)
    ok("Meta+Ctrl+L covers the display and keeps every key")

    run("kill -KILL " .. first)
    wait_for("tam-hide to come back",
        "p=$(pgrep -o -x tam-hide) && [ $p != " .. first .. " ]")
    assert(settled("again") == covered, "not covered after tam-hide died")
    ok("tam-hide killed: it comes back, and the display stays covered")

    monitor("sendkey ctrl-alt-f2")
    wait_for("VT 2 while covered", "test $(fgconsole) = 2")
    monitor("sendkey ctrl-alt-f1")
    wait_for("VT 1", "test $(fgconsole) = 1")
    assert(settled("back-covered") == covered, "not covered after a VT")
    ok("Ctrl+Alt+F2 leaves for a login prompt, and coming back is covered")

    unlock()
    assert(settled("uncovered") == open, "not the same picture after it")
    run("rm -f /tmp/answer")
    type_text("touch /tmp/answer\n")
    wait_for("the shell to answer", "test -e /tmp/answer")
    ok("the password brings the same picture and shell back")

    -- When it cannot start, nothing may be covered.
    run("mv /etc/pam.d /etc/pam.off")
    type_text("clear\n")
    settled("bare")
    key("meta_l-ctrl-l")
    wait_for("tam-hide to give up", "sleep 0.5; ! pgrep -x tam-hide")
    run("mv /etc/pam.off /etc/pam.d; rm -f /tmp/answer")
    settled("not-locked")
    type_text("touch /tmp/answer\n")
    wait_for("the shell without a cover", "test -e /tmp/answer")
    ok("tam-hide that cannot check a password covers nothing")

    -- The last shell ends behind the cover: the login shell must not show.
    key("ret")
    type_text("sleep 4; exit\n")
    key("meta_l-ctrl-l")
    cover_pid()
    run("sleep 5")
    assert(run("pgrep -x tam-balm") == balm, "ended while covered")
    unlock()
    expect_text_console("it ends only once uncovered")
end

local function check_macros()
    local function waits(what, name, file, expected)
        run("rm -f " .. file)
        monitor("sendkey " .. name .. " 10")
        run("sleep 0.5")
        local _, ran = run("test -e " .. file)
        assert(ran ~= 0, what .. " ran before Enter")
        monitor("sendkey ret 10")
        wait_for(what, "test \"$(cat " .. file .. ")\" = \"$(printf '" ..
            expected .. "')\"")
        ok(what)
    end
    waits("Meta+Alt+C types its macro once", "meta_l-alt-c", "/tmp/macro",
        "first")
    waits("a macro of two lines waits for Enter", "meta_l-alt-slash",
        "/tmp/lines", "a\\nb")
    save_macros("second")
    run("sleep 0.5")
    waits("an edited macro works at once", "meta_l-alt-c", "/tmp/macro",
        "second")
    type_text("sh /share/secret.sh\n")
    wait_for("the password prompt", "test -e /tmp/asking")
    monitor("sendkey meta_l-alt-c 10")
    run("sleep 0.5")
    type_text("typed\n")
    wait_for("the password", "test -s /tmp/secret")
    assert(run("cat /tmp/secret") == "typed", "a macro went to a password")
    ok("no macro goes to a password prompt")
end

local function check_all()
    read_until(machine.ser_out, "READY\r?\n")
    wait_for("the login shell", "pgrep -u tam -x bash")
    wait_for("the display driver", "test -e /dev/dri/card0")
    assert(not ours(screenshot("before")), "the console looks like ours")

    save_macros("first")
    start_balm("tam-balm")
    ok("takes the display from the text console")
    local pid = run("pgrep -x tam-balm")

    type_text("echo Typed-OK > /tmp/typed\n")
    wait_for("the typed command", "test -s /tmp/typed")
    assert(run("cat /tmp/typed") == "Typed-OK", "wrong text was typed")
    ok("keys reach the program")
    check_macros()

    run("sleep 1") -- the shell's prompt has settled
    local usage = "sed 's/.*) //' /proc/" .. pid ..
        "/stat | cut -d' ' -f12,13; grep ctxt /proc/" .. pid .. "/status"
    away_from_the_minute()
    local before = run(usage)
    run("sleep 5")
    local after = run(usage)
    assert(before == after, "not idle: " .. before .. " -> " .. after)
    ok("no wake-ups in 5 idle seconds")
    local pss = tonumber((run("awk '/^Pss:/{print $2}' /proc/" .. pid ..
        "/smaps_rollup")))
    print(("vm " .. MACHINE .. ": tam-balm uses %.1f MB (limit %.1f MB)"):format(pss / 1024,
        MEMORY_LIMIT_KB / 1024))
    assert(pss <= MEMORY_LIMIT_KB, "over the memory limit")

    type_text("seq 200\n")
    run("sleep 1")
    local bottom = settled("bottom")

    -- PrtSc saves a PNG matching QEMU's own picture of the screen, and shows
    -- its path on the status line until the next key.
    run("rm -rf /home/tam/Pictures")
    key("sysrq")
    wait_for("screenshot file", "ls /home/tam/Pictures/screenshot-*.png")
    wait_for("screenshot writer to finish",
        "test $(pgrep -x tam-balm | wc -l) = 1")
    local shot_path = run("ls /home/tam/Pictures/screenshot-*.png")
    assert(shot_path:match("^/home/tam/Pictures/screenshot%-%d%d%d%d%-%d%d%-%d%d_%d%d%-%d%d%-%d%d%-[%w]+%.png$"),
        "unexpected screenshot name: " .. shot_path)
    local with_notice = wait_for_picture("screenshot notice on status line",
        "shot-notice", function(p) return p ~= bottom end)
    -- Only the status line changed; the terminal body below it is unchanged.
    local body_offset = WIDTH * 40 * 3 + 1
    assert(with_notice:sub(body_offset) == bottom:sub(body_offset),
        "screenshot notice altered the terminal body")
    monitor("sendkey backspace 10")
    wait_for_picture("status line restored after key", "shot-cleared",
        function(p) return p == bottom end)
    local b64 = run("base64 -w0 '" .. shot_path .. "'")
    write(DIR .. "/prtsc.b64", b64)
    sh("base64 -d " .. DIR .. "/prtsc.b64 > " .. DIR .. "/prtsc.png && " ..
        "rm -f " .. DIR .. "/prtsc.b64 && " ..
        "pngtopnm " .. DIR .. "/prtsc.png > " .. DIR .. "/prtsc.ppm")
    local pdata = read(DIR .. "/prtsc.ppm")
    local pw, ph, pstart = pdata:match("^P6%s+(%d+)%s+(%d+)%s+255%s()")
    assert(tonumber(pw) == WIDTH and tonumber(ph) == HEIGHT,
        "wrong screenshot size: " .. tostring(pw) .. "x" .. tostring(ph))
    assert(pdata:sub(pstart) == bottom,
        "PrtSc PNG does not match QEMU screendump")
    ok("PrtSc saves a pixel-exact PNG and shows its path until the next key")

    local function scrolls(what, back, forward)
        monitor(back)
        wait_for_picture(what .. " to scroll back", "scrolled",
            function(p) return p ~= bottom end)
        monitor(forward)
        wait_for_picture(what .. " to return", "returned",
            function(p) return p == bottom end)
        ok(what .. ": back and forward")
    end
    scrolls("PgUp and PgDn", "sendkey pgup 10", "sendkey pgdn 10")
    wait_for("a mouse", "grep -qi mouse /proc/bus/input/devices")
    scrolls("the mouse wheel", "mouse_move 0 0 1", "mouse_move 0 0 -1")

    -- Far enough to stop at the top left, however the mouse speeds up.
    local function corner()
        for _ = 1, 20 do
            monitor("mouse_move -200 -200")
        end
    end
    local plain = screenshot("plain")
    corner()
    local cornered = wait_for_picture("the pointer", "pointer",
        function(p) return p ~= plain end)
    monitor("mouse_move 120 120")
    wait_for_picture("the pointer to move", "moved",
        function(p) return p ~= plain and p ~= cornered end)
    corner()
    wait_for_picture("no trail behind the pointer", "cornered",
        function(p) return p == cornered end)
    monitor("sendkey backspace 10") -- nothing to erase
    wait_for_picture("typing to hide the pointer", "hidden",
        function(p) return p == plain end)
    ok("the pointer moves, leaves no trail, and typing hides it")

    -- The same command on every line, so it does not matter which one the
    -- mouse is on. The pointer keeps its height while it goes sideways.
    local function sweep(dx)
        for _ = 1, 30 do
            monitor("mouse_move " .. dx .. " 0")
        end
        run("sleep 0.2")
    end
    local function button(state)
        monitor("mouse_button " .. state)
        run("sleep 0.2")
    end
    local function fill_screen()
        run("rm -f /tmp/pasted")
        type_text("clear; yes 'touch /tmp/pasted' | head -n 99\n")
        run("sleep 1")
    end
    local function pasted(what)
        monitor("sendkey ret 10")
        wait_for(what, "test -e /tmp/pasted")
        ok(what)
    end
    fill_screen()
    monitor("mouse_move 0 100") -- off the status line
    sweep(-200)
    button(1)
    sweep(200)
    button(0)
    monitor("sendkey ctrl-shift-v 10")
    pasted("a drag copies and Ctrl+Shift+V pastes")

    fill_screen()
    sweep(-200)
    for _ = 1, 3 do
        monitor("mouse_button 1")
        monitor("mouse_button 0")
    end
    run("sleep 0.2")
    button(4) -- the middle one, which does nothing
    button(0)
    monitor("sendkey ret 10")
    run("sleep 0.5")
    local _, untouched = run("test ! -e /tmp/pasted")
    assert(untouched == 0, "the middle button pasted")
    button(2)
    button(0)
    pasted("a triple click copies a line and a right click pastes")

    -- A program that asks for the mouse, and writes down what it hears.
    run("rm -f /tmp/mouse")
    type_text("clear; sh /share/mouse.sh\n")
    wait_for("the program to ask for the mouse", "test -e /tmp/mouse")
    run("sleep 0.5")
    local function heard(what, pattern)
        wait_for(what, "cat -v /tmp/mouse | grep -q '" .. pattern .. "'")
    end
    local function size_heard()
        return run("stat -c %s /tmp/mouse")
    end
    local function move(dx)
        monitor("mouse_move " .. dx .. " 0")
        run("sleep 0.2")
    end
    button(1)
    heard("a press", "\\[<0;[0-9]*;[0-9]*M")
    move(60)
    heard("a drag", "\\[<32;[0-9]*;[0-9]*M")
    button(0)
    heard("a release", "\\[<0;[0-9]*;[0-9]*m")
    button(4)
    button(0)
    heard("a middle click", "\\[<1;[0-9]*;[0-9]*m")
    button(2)
    button(0)
    heard("a right click", "\\[<2;[0-9]*;[0-9]*m")
    monitor("mouse_move 0 0 1")
    heard("the wheel up", "\\[<64;")
    monitor("mouse_move 0 0 -1")
    heard("the wheel down", "\\[<65;")
    ok("a program that asks hears the buttons, dragging and the wheel")

    local before_shift = size_heard()
    monitor("sendkey shift 1500")
    run("sleep 0.2")
    button(1)
    move(-60)
    button(0)
    run("sleep 1.5")
    assert(size_heard() == before_shift, "Shift did not keep the mouse")
    ok("with Shift held the mouse stays with tam-balm")

    run(": > /tmp/mouse")
    button(1)
    heard("a press before leaving", "\\[<0;[0-9]*;[0-9]*M")
    monitor("sendkey ctrl-alt-f2")
    wait_for("VT 2", "test $(fgconsole) = 2")
    button(0)
    monitor("sendkey ctrl-alt-f1")
    wait_for("VT 1", "test $(fgconsole) = 1")
    heard("the release on leaving", "\\[<0;[0-9]*;[0-9]*m")
    ok("leaving the VT lets go of a held button")
    run("pkill -x cat")
    run("sleep 0.5")
    local unanswered = settled("unanswered")
    monitor("sendkey ret 10") -- and hide the pointer
    wait_for_picture("the next prompt", "typed",
        function(p) return p ~= unanswered end)
    local picture = settled("typed")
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

    local staying = settled("staying")
    monitor("sendkey meta_l-shift-q 10")
    wait_for_picture("the question", "asking",
        function(p) return p ~= staying end)
    monitor("sendkey esc 10")
    wait_for_picture("the question to go", "stayed",
        function(p) return p == staying end)
    monitor("sendkey meta_l-shift-q 10")
    wait_for_picture("the question again", "asking",
        function(p) return p ~= staying end)
    monitor("sendkey ret 10")
    expect_text_console("Meta+Shift+Q asks, then returns to the login shell")

    start_balm("tam-balm")
    monitor("sendkey meta_l-q")
    expect_text_console("Meta+Q returns to the login shell")

    start_balm("tam-balm")
    run("pkill -KILL -x tam-balm")
    expect_text_console("a crash returns to the login shell")

    start_balm("tam-balm -e sh; echo $? > /tmp/status")
    type_text("exit 7\n")
    expect_text_console("the program's exit returns to the login shell")
    assert(run("cat /tmp/status") == "7", "the exit status was lost")

    start_balm("tam-balm; echo $? > /tmp/status")
    type_text("exit 7\n")
    expect_text_console("the last shell's exit returns to the login shell")
    assert(run("cat /tmp/status") == "0", "a shell's exit counted as failure")

    start_balm("tam-balm")
    run("pkill -TERM -x tam-balm")
    expect_text_console("SIGTERM returns to the login shell")

    blank_after(2)
    start_balm("tam-balm")
    wait_for_lit(0, "the idle display to blank")
    local blank_pid = run("pgrep -x tam-balm")
    local used = "sed 's/.*) //' /proc/" .. blank_pid ..
        "/stat | cut -d' ' -f12,13; grep ctxt /proc/" .. blank_pid .. "/status"
    away_from_the_minute()
    local first = run(used)
    run("sleep 5")
    assert(first == run(used), "not idle while blank")
    ok("an idle display blanks, then nothing wakes")
    monitor("mouse_move 30 30")
    wait_for_lit(1, "the mouse to wake it")
    wait_for_lit(0, "it to blank after the mouse")
    ok("moving the mouse wakes it")
    monitor("sendkey x 10")
    wait_for_lit(1, "a key to wake it")
    run("rm -f /tmp/woke")
    type_text("echo awake > /tmp/woke\n")
    wait_for("typing after waking", "test -s /tmp/woke")
    ok("the key that wakes it does not reach the program")
    wait_for_lit(0, "it to blank again")
    monitor("sendkey ctrl-alt-f2")
    wait_for("VT 2 from a blank display", "test $(fgconsole) = 2")
    monitor("sendkey ctrl-alt-f1")
    wait_for("VT 1", "test $(fgconsole) = 1")
    wait_for_picture("a picture after coming back", "woken", ours)
    ok("a blank display lets go of the VT and comes back lit")
    run("pkill -TERM -x tam-balm")
    expect_text_console("and returns to the login shell")
    run("rm /home/tam/.config/tamlinux/idle.ini")

    check_pkexec()
    check_handoff()
    check_login()
    if GROW_PROFILE then
        check_default_login()
    end
end

-- Three displays --------------------------------------------------------

-- Without QEMU's display there are no screenshots here, so these checks ask
-- the kernel what is lit. What is drawn is checked above and by unit tests.
local function make_displays()
    local lines = { "set -e", "modprobe vkms create_default_dev=0",
        "cd /sys/kernel/config/vkms", "mkdir three", "cd three" }
    local function add(text)
        lines[#lines + 1] = text
    end
    for n = 0, 2 do
        add(("mkdir planes/p%d crtcs/c%d encoders/e%d connectors/n%d")
            :format(n, n, n, n))
        add(("echo 1 > planes/p%d/type"):format(n)) -- primary
        add(("ln -s $PWD/crtcs/c%d planes/p%d/possible_crtcs/"):format(n, n))
        add(("ln -s $PWD/crtcs/c%d encoders/e%d/possible_crtcs/")
            :format(n, n))
        add(("ln -s $PWD/encoders/e%d connectors/n%d/possible_encoders/")
            :format(n, n))
    end
    add("echo 1 > enabled")
    write(DIR .. "/share/displays.sh", table.concat(lines, "\n") .. "\n")
end

local function make_password_program()
    write(DIR .. "/share/secret.sh", "stty -echo\n: > /tmp/asking\n" ..
        "read -r word\nstty echo\necho \"$word\" > /tmp/secret\n")
end

local function make_mouse_program()
    write(DIR .. "/share/mouse.sh", table.concat({ "stty raw -echo",
        "printf '\\033[?1002h\\033[?1006h'", "cat > /tmp/mouse",
        "printf '\\033[?1002l\\033[?1006l'", "stty sane" }, "\n") .. "\n")
end

-- The size of the terminal that has the keyboard.
local function size()
    run("rm -f /tmp/size")
    type_text("stty size > /tmp/size\n")
    wait_for("the terminal's size", "test -s /tmp/size")
    local rows, cols = run("cat /tmp/size"):match("(%d+) (%d+)")
    return { rows = tonumber(rows), cols = tonumber(cols) }
end

local function shells(pid, count)
    wait_for(count .. " terminals",
        "test $(pgrep -c -x -P " .. pid .. " tam-clam) = " .. count)
end

local function check_three()
    read_until(machine.ser_out, "READY\r?\n")
    wait_for("the login shell", "pgrep -u tam -x bash")
    local _, status = run("sh /share/displays.sh")
    assert(status == 0, "could not make three virtual displays")
    wait_for("the display driver", "test -e /dev/dri/card0")

    type_text("tam-balm\n")
    wait_for("tam-balm to start", "pgrep -x tam-balm")
    local pid = run("pgrep -x tam-balm")
    shells(pid, 3)
    wait_for_lit(3, "three lit displays")
    ok("three displays, one terminal each")

    -- Each keyboard move lands on another terminal.
    local ttys = {}
    for n = 1, 3 do
        run("rm -f /tmp/tty")
        type_text("tty > /tmp/tty\n")
        wait_for("the terminal's name", "test -s /tmp/tty")
        local name = run("cat /tmp/tty")
        assert(not ttys[name], "Meta+period stayed on " .. name)
        ttys[name] = n
        key("meta_l-dot")
    end
    ok("Meta+period goes round three terminals")

    local function focused_tty()
        run("rm -f /tmp/tty")
        type_text("tty > /tmp/tty\n")
        wait_for("the terminal's name", "test -s /tmp/tty")
        return ttys[run("cat /tmp/tty")]
    end
    key("meta_l-right")
    assert(focused_tty() == 2, "Meta+Right did not move to display 2")
    key("meta_l-right")
    assert(focused_tty() == 3, "Meta+Right did not move to display 3")
    key("meta_l-right")
    assert(focused_tty() == 1, "Meta+Right did not wrap to display 1")
    key("meta_l-left")
    assert(focused_tty() == 3, "Meta+Left did not wrap to display 3")
    key("meta_l-left")
    assert(focused_tty() == 2, "Meta+Left did not move to display 2")
    key("meta_l-left")
    assert(focused_tty() == 1, "Meta+Left did not return to display 1")
    ok("Meta+Left and Meta+Right move and wrap across three displays")

    local function click(dx, only_move)
        for _ = 1, 30 do
            monitor("mouse_move " .. dx .. " 0")
        end
        run("sleep 0.2")
        if not only_move then
            monitor("mouse_button 1")
            monitor("mouse_button 0")
            run("sleep 0.2")
        end
        run("rm -f /tmp/tty")
        type_text("tty > /tmp/tty\n")
        wait_for("the terminal's name", "test -s /tmp/tty")
        return ttys[run("cat /tmp/tty")]
    end
    wait_for("a mouse", "grep -qi mouse /proc/bus/input/devices")
    assert(click(-200, true) == 1, "the keyboard did not go left with it")
    assert(click(200, true) == 3, "the keyboard did not go right with it")
    ok("the keyboard goes with the pointer to another display")
    -- Keys move the keyboard away; a click where the pointer is brings it
    -- back.
    key("meta_l-dot")
    assert(click(200) == 3, "a click did not bring the keyboard back")
    assert(click(-200) == 1, "a click on the left did not move the keyboard")
    assert(click(200) == 3, "a click on the right did not move the keyboard")
    assert(click(-200) == 1, "a click did not move the keyboard back")
    ok("a click moves the keyboard to the display clicked")

    run("sleep 1")
    local usage = "sed 's/.*) //' /proc/" .. pid ..
        "/stat | cut -d' ' -f12,13; grep ctxt /proc/" .. pid .. "/status"
    away_from_the_minute()
    local before = run(usage)
    run("sleep 5")
    local after = run(usage)
    assert(before == after, "not idle: " .. before .. " -> " .. after)
    ok("no wake-ups in 5 idle seconds")
    local pss = tonumber((run("awk '/^Pss:/{print $2}' /proc/" .. pid ..
        "/smaps_rollup")))
    print(("vm " .. MACHINE .. ": tam-balm uses %.1f MB with three displays"):format(
        pss / 1024))

    key("meta_l-2")
    shells(pid, 6)
    key("meta_l-tab")
    shells(pid, 6)
    ok("Meta+2 starts three more and Meta+Tab goes back")

    local function where()
        run("rm -f /tmp/tty")
        type_text("tty > /tmp/tty\n")
        wait_for("the terminal's name", "test -s /tmp/tty")
        return run("cat /tmp/tty")
    end
    key("meta_l-dot")
    key("meta_l-2")
    local at, children = where(), run("pgrep -x -P " .. pid .. " tam-clam")
    assert(ask_handoff(pid, "ok") == "ok")
    wait_for_lit(3, "three lit displays after a handoff")
    assert(where() == at, "a handoff moved the keyboard or the workspace")
    assert(run("pgrep -x -P " .. pid .. " tam-clam") == children, "the shells changed")
    ok("a handoff keeps the workspaces, the focus and the shells")
    key("meta_l-tab")
    key("meta_l-comma")

    monitor("sendkey ctrl-alt-f2")
    wait_for("VT 2", "test $(fgconsole) = 2")
    monitor("sendkey ctrl-alt-f1")
    wait_for("VT 1", "test $(fgconsole) = 1")
    wait_for_lit(3, "three lit displays after a VT switch")
    ok("a VT switch brings all three back")

    local function plug(connector, connected)
        local _, status = run(("echo %d > /sys/kernel/config/vkms/three/" ..
            "connectors/n%d/status"):format(connected and 1 or 2, connector))
        assert(status == 0, "cannot unplug a virtual display")
    end
    local function hear(what)
        run("rm -f /tmp/heard")
        type_text("touch /tmp/heard\n")
        wait_for("a terminal to hear the keyboard " .. what,
            "test -e /tmp/heard")
    end
    for n = 0, 2 do
        plug(n, false)
        wait_for_lit(2, "two lit displays")
        shells(pid, 6)
        hear("with a display unplugged")
        plug(n, true)
        wait_for_lit(3, "three lit displays again")
        shells(pid, 6)
    end
    ok("each display unplugs and returns, and no terminal closes")
    for n = 0, 2 do
        plug(n, false)
    end
    run("sleep 1")
    shells(pid, 6)
    for n = 0, 2 do
        plug(n, true)
    end
    wait_for_lit(3, "three lit displays after none")
    hear("after having no display")
    ok("unplugging every display keeps the programs running")

    key("meta_l-ctrl-l")
    cover_pid()
    for n = 0, 2 do
        plug(n, false)
    end
    run("sleep 1; rm -f /tmp/heard")
    type_text("touch /tmp/heard\n")
    for n = 0, 2 do
        plug(n, true)
    end
    wait_for_lit(3, "three lit displays while covered")
    run("sleep 3") -- the wrong password has been refused
    assert(run("ls /tmp/heard 2>/dev/null || true") == "", "not covered")
    unlock()
    shells(pid, 6)
    hear("after the cover")
    ok("displays leave and return under the cover, and the password works")

    start_wait_handoff(pid)
    plug(0, false)
    assert(finish_wait_handoff(pid) == "ok")
    wait_for_lit(2, "two lit displays after a handoff")
    shells(pid, 6)
    hear("after a display left during a handoff")
    start_wait_handoff(pid)
    plug(1, false)
    plug(2, false)
    assert(finish_wait_handoff(pid) == "ok")
    shells(pid, 6)
    for n = 0, 2 do
        plug(n, true)
    end
    wait_for_lit(3, "three lit displays after a handoff to none")
    hear("after a handoff to no display")
    shells(pid, 6)
    ok("displays may leave during a handoff, even all of them")

    key("meta_l-q")
    shells(pid, 5)
    key("meta_l-1")
    shells(pid, 6)
    ok("Meta+Q closes one terminal and its number starts another")

    local left = 6
    for _, workspace in ipairs({ "1", "2" }) do
        key("meta_l-" .. workspace)
        for _ = 1, 3 do
            key("meta_l-q")
            left = left - 1
            if left > 0 then -- else the login shell would get the key
                shells(pid, left)
                key("meta_l-dot")
            end
        end
    end
    wait_for("closing the last terminal", "! pgrep -x tam-balm")
    wait_for("the kernel's keyboard",
        "kbd_mode -C /dev/tty1 | grep -qi unicode")
    run("rm -f /tmp/back")
    type_text("touch /tmp/back\n")
    wait_for("the login shell to hear the keyboard", "test -e /tmp/back")
    ok("closing the last terminal returns to the login shell")

    -- The mode is changed, and kept for the next start.
    local function restart()
        type_text("tam-balm\n")
        wait_for("tam-balm to start", "pgrep -x tam-balm")
        wait_for_lit(3, "three lit displays")
        return run("pgrep -x tam-balm")
    end
    local function saved(mode)
        wait_for("the saved mode " .. mode, "grep -qx " .. mode ..
            " /home/tam/.local/state/tam-balm/mode")
    end
    pid = restart()
    shells(pid, 3)
    key("meta_l-shift-m")
    saved("mirror")
    run("pkill -TERM -x tam-balm")
    wait_for("tam-balm to end", "! pgrep -x tam-balm")
    wait_for("the kernel's keyboard",
        "kbd_mode -C /dev/tty1 | grep -qi unicode")
    pid = restart()
    run("sleep 1")
    shells(pid, 1) -- every display shows the first terminal
    ok("Meta+Shift+M changes to Mirror, which the next start keeps")
    key("meta_l-shift-m")
    saved("wend")
    key("meta_l-shift-m")
    saved("tuple")
    shells(pid, 3)
    ok("then Wend, then Set again with its three terminals")

    -- From the top left corner, along the status line until a click lands
    -- on the mode's name.
    for _ = 1, 30 do
        monitor("mouse_move -200 -200")
    end
    local clicked = false
    for _ = 1, 60 do
        monitor("mouse_move 6 0")
        monitor("mouse_button 1")
        monitor("mouse_button 0")
        run("sleep 0.2")
        if select(2, run("grep -qx mirror " ..
                "/home/tam/.local/state/tam-balm/mode")) == 0 then
            clicked = true
            break
        end
    end
    assert(clicked, "no click on the status line changed the mode")
    ok("a click on the mode in the status line changes it")
    key("meta_l-shift-m")
    saved("wend")
    key("meta_l-shift-m")
    saved("tuple")

    run("pkill -TERM -x tam-balm")
    wait_for("tam-balm to end", "! pgrep -x tam-balm")
    wait_for("the kernel's keyboard",
        "kbd_mode -C /dev/tty1 | grep -qi unicode")
    blank_after(3)
    pid = restart()
    wait_for_lit(0, "three idle displays to blank")
    key("shift")
    wait_for_lit(1, "one display to wake")
    key("meta_l-dot")
    wait_for_lit(2, "the next display to wake")
    shells(pid, 3)
    ok("a key wakes only the display it is for")
    -- Keep using this one; the other's own time runs out.
    for _ = 1, 8 do -- well past the other's three seconds
        key("shift")
        run("sleep 0.5")
    end
    wait_for_lit(1, "only the unused display to blank")
    ok("each display blanks by its own time")
end

local function boot(displays, checks)
    start(kernel, displays)
    read_until(machine.mon_out, "%(qemu%) $")
    local passed, message = xpcall(checks, debug.traceback)
    if not machine.stopped then
        machine.mon_in:write("quit\n")
    end
    if not passed then
        io.stderr:write("vm ", MACHINE, ": FAILED: ", tostring(message), "\n")
        os.exit(1)
    end
    machine.mon_out:read("a") -- until it has gone
end

kernel = capture("uname -r")
build_image(kernel)
if MACHINE == "cover" then
    boot(ONE, check_cover)
elseif MACHINE == "sleep" then
    boot(ONE, check_sleep)
elseif MACHINE == "one" then
    make_mouse_program()
    make_password_program()
    boot(ONE, check_all)
else
    make_displays()
    boot(THREE, check_three)
end
