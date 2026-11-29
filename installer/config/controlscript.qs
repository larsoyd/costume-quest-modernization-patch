function Controller()
{
    // the configured folder is a linux one, unless the command line chose another
    if (systemInfo.kernelType == "winnt" && installer.value("TargetDir").indexOf("/.local/share/") >= 0)
        installer.setValue("TargetDir", installer.value("ApplicationsDirUser") + "/costume-quest-modernization-patch");
    if (installer.isInstaller() && installer.isCommandLineInstance())
        removeEarlier();
}

function earlierTool()
{
    var exe = systemInfo.kernelType == "winnt" ? ".exe" : "";
    return installer.value("TargetDir") + "/uninstall-modernization-patch" + exe;
}

// an old install holds the folder, its uninstaller restores the game first
function removeEarlier()
{
    var tool = earlierTool();
    if (!installer.fileExists(tool))
        return;
    installer.execute(tool, ["purge", "--confirm-command"]);
    if (installer.fileExists(tool))
        installer.performOperation("Delete", [tool]);
    installer.performOperation("Rmdir", [installer.value("TargetDir")]);
}

Controller.prototype.IntroductionPageCallback = function()
{
    var page = gui.currentPageWidget();
    if (page == null)
        return;
    var earlier = installer.fileExists(earlierTool()) ?
        "An earlier install of this fix was found. It is removed first, which puts the original game file back " +
        "before the new one is patched.<br><br>" : "";
    page.MessageLabel.setText(
        "This installs a fix for Costume Quest so it plays properly on screens wider than 16:9, such as " +
        "3440x1440, and runs at your screen's refresh rate.<br><br>" +
        "It changes the game's own program file in your Steam folder and keeps a copy of the original. " +
        "You can undo it at any time with the uninstaller this setup leaves behind.<br><br>" + earlier +
        "Please quit the game before you continue.");
}

Controller.prototype.TargetDirectoryPageCallback = function()
{
    removeEarlier();
}
