var windows = systemInfo.kernelType == "winnt";
var exes = windows ? ["/Cq.exe"] : ["/Cq.bin.x86", "/Cq.exe"];
// current mode of the primary screen, else the first connected one
var linuxScreen = "xrandr --query 2>/dev/null | awk '/ connected/ { p = / connected primary/ ? 2 : 1 } " +
    "!/ connected/ && p && /\\*/ { for (i = 2; i <= NF; i++) if ($i ~ /\\*/) { r = $i; gsub(/[*+]/, \"\", r); " +
    "m[p] = $1 \" \" (r + 0 > 0 ? int(r + 0.5) : \"\") } p = 0 } END { print (2 in m) ? m[2] : m[1] }'";
var windowsScreen = "Get-CimInstance Win32_VideoController | Where-Object CurrentHorizontalResolution | " +
    "Select-Object -First 1 | ForEach-Object { '{0}x{1} {2}' -f $_.CurrentHorizontalResolution, " +
    "$_.CurrentVerticalResolution, $_.CurrentRefreshRate }";

function gameExe(dir)
{
    for (var i = 0; dir != "" && i < exes.length; i++)
        if (installer.fileExists(dir + exes[i]))
            return exes[i];
    return "";
}

function hasGame(dir)
{
    return gameExe(dir) != "";
}

// windows settings live in appdata, under proton inside the game's prefix
function optionsFile(dir)
{
    var tail = "/Doublefine/CostumeQuest/options.sav";
    if (windows)
        return installer.environmentVariable("APPDATA").replace(/\\/g, "/") + tail;
    if (gameExe(dir) == "/Cq.exe")
        return dir + "/../../compatdata/115100/pfx/drive_c/users/steamuser/AppData/Roaming" + tail;
    var data = installer.environmentVariable("XDG_DATA_HOME");
    return (data != "" ? data : installer.value("HomeDir") + "/.local/share") + "/doublefine/costumequest/options.sav";
}

function steamGuess()
{
    if (!windows)
        return installer.value("HomeDir") + "/.local/share/Steam/steamapps/common/Costume Quest";
    var steam = installer.value("HKEY_CURRENT_USER\\Software\\Valve\\Steam\\SteamPath", "C:/Program Files (x86)/Steam");
    return steam.replace(/\\/g, "/") + "/steamapps/common/Costume Quest";
}

function screenMode()
{
    if (windows)
        return installer.execute("powershell", ["-NoProfile", "-NonInteractive", "-Command", windowsScreen]);
    return installer.execute("/bin/sh", ["-c", linuxScreen]);
}

function Component()
{
    component.loaded.connect(this, Component.prototype.loaded);
}

Component.prototype.loaded = function()
{
    if (!installer.isInstaller())
        return;
    installer.setDefaultPageVisible(QInstaller.ComponentSelection, false);
    installer.setDefaultPageVisible(QInstaller.StartMenuSelection, false);
    if (installer.addWizardPage(component, "GameDirPage", QInstaller.ReadyForInstallation)) {
        var page = component.userInterface("GameDirPage");
        page.browse.clicked.connect(this, Component.prototype.browse);
        page.gameDir.textChanged.connect(this, Component.prototype.check);
        page.resolution.textChanged.connect(this, Component.prototype.check);
        page.refresh.textChanged.connect(this, Component.prototype.check);
        // read every default first, filling a field runs check() which overwrites them
        var guess = installer.value("GameDir", steamGuess());
        var screen = screenMode();
        var found = screen ? String(screen[0]).trim().split(" ") : [];
        var res = installer.value("Resolution", found.length > 0 ? found[0] : "");
        var hz = installer.value("Refresh", found.length > 1 ? found[1] : "");
        page.gameDir.text = hasGame(guess) ? guess : "";
        page.resolution.text = res;
        page.refresh.text = hz;
        Component.prototype.check();
    }
}

Component.prototype.browse = function()
{
    var page = component.userInterface("GameDirPage");
    var dir = QFileDialog.getExistingDirectory("Costume Quest folder", page.gameDir.text);
    if (dir)
        page.gameDir.text = dir;
}

function displayProblem(dir, res, hz)
{
    if (res == "")
        return "";
    var m = /^(\d+)x(\d+)$/.exec(res);
    if (!m)
        return "Use WIDTHxHEIGHT, for example 3440x1440.";
    var w = parseInt(m[1], 10), h = parseInt(m[2], 10);
    if (w < 640 || h < 480 || w > 16384 || h > 8192)
        return "That size is outside what the game accepts.";
    if (hz != "" && (!/^\d+$/.test(hz) || parseInt(hz, 10) < 1 || parseInt(hz, 10) > 1000))
        return "Give the refresh rate as a whole number, for example 144, or leave it empty to keep the game's.";
    if (!installer.fileExists(optionsFile(dir)))
        return "Start the game once so it saves its settings, or leave the size empty.";
    return "";
}

Component.prototype.check = function()
{
    var page = component.userInterface("GameDirPage");
    var dir = page.gameDir.text;
    var res = page.resolution.text.trim();
    var hz = page.refresh.text.trim();
    var dirOk = hasGame(dir);
    var problem = displayProblem(dir, res, hz);
    page.state.text = dirOk ? "Found the game." : "This folder has no " + exes.join(" or ").replace(/\//g, "") + ".";
    page.resState.text = problem;
    gui.pageWidgetByObjectName("DynamicGameDirPage").complete = dirOk && problem == "";
    installer.setValue("GameDir", dirOk ? dir : "");
    installer.setValue("Resolution", problem == "" ? res : "");
    installer.setValue("Refresh", problem == "" ? hz : "");
}

Component.prototype.createOperations = function()
{
    component.createOperations();
    var dir = installer.value("GameDir");
    if (!hasGame(dir))
        throw new Error("No game folder chosen, or it has no game in it.");
    var res = installer.value("Resolution", "");
    var hz = installer.value("Refresh", "");
    if (displayProblem(dir, res, hz) != "")
        throw new Error(displayProblem(dir, res, hz));
    var tool = "@TargetDir@/cq-modernize" + (windows ? ".exe" : "");
    var options = ["--options", optionsFile(dir)];
    component.addOperation("Execute", "{0}", tool, "install", "--game-dir", dir,
        "UNDOEXECUTE", tool, "uninstall", "--game-dir", dir);
    if (res != "") {
        var config = [tool, "config"].concat(options, ["--resolution", res], hz != "" ? ["--refresh", hz] : []);
        component.addOperation.apply(component, ["Execute", "{0}"].concat(config,
            ["UNDOEXECUTE", tool, "config"], options, ["--restore"]));
    }
}
