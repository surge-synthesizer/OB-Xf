OB-Xf: The continuation of the GPL3 OB-Xd synth

To install OB-Xf in your home directory, unzip the whole archive, open a
terminal in the unzipped folder, and run

    bash install-to-home.sh

Do not use sudo. This installs

    VST3               ~/.vst3
    CLAP               ~/.clap
    LV2                ~/.lv2
    Standalone         ~/.local/bin
    Patches, themes    ~/.local/share/Surge Synth Team/OB-Xf
                       (or under $XDG_DATA_HOME, if you set it)

Then rescan plugins in your DAW. To upgrade, run the script from the newer
zip. To uninstall, run

    bash install-to-home.sh --uninstall

Both ask before replacing or removing the factory patches and themes, since
anything you added to those folders is lost. Add --yes to skip the question.
Patches and settings in your Documents folder are never touched.
