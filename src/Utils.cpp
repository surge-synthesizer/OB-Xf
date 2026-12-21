/*
 * OB-Xd was originally written by Vadim Filatov, and then a version
 * was released under the GPL3 at https://github.com/reales/OB-Xd.
 * Subsequently, the product was continued by DiscoDSP and the copyright
 * holders as an excellent closed source product.
 *
 * This repository is a successor to OB-Xd version 2.11.
 * Copyright 2013-2025 by the authors as indicated in the original release,
 * and subsequent authors as per GitHub transaction log.
 *
 * OB-Xf is released under the GNU General Public Licence v3 or later
 * (GPL-3.0-or-later). The license is found in the file "LICENSE"
 * in the root of this repository or at:
 * https://www.gnu.org/licenses/gpl-3.0.en.html
 *
 * Source code is available at https://github.com/surge-synthesizer/OB-Xf
 */

#include "Utils.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include "sst/plugininfra/paths.h"
#include "sst/plugininfra/strnatcmp.h"
#include "Utils.h"

#include <algorithm>
#include <iostream>

namespace
{
// no home directory (a service with no HOME and no account): keep user data in a temp folder
juce::File noHomeFolder(const char *why)
{
    static const juce::File folder = [why] {
        auto f =
            Utils::fsPathToJuceFile(sst::plugininfra::paths::createTemporaryDirectory("OB-Xf"));
        std::cerr << "OB-Xf: " << why << ". Keeping user data in " << f.getFullPathName()
                  << " until it is cleared." << std::endl;
        return f;
    }();
    return folder;
}

#if JUCE_IOS
void copyDirectoryContents(const juce::File &sourceRoot, const juce::File &destRoot)
{
    if (!sourceRoot.isDirectory())
        return;

    destRoot.createDirectory();

    for (const auto &entry :
         juce::RangedDirectoryIterator(sourceRoot, true, "*", juce::File::findFilesAndDirectories))
    {
        const auto source = entry.getFile();
        const auto relativePath = source.getRelativePathFrom(sourceRoot);
        const auto target = destRoot.getChildFile(relativePath);

        if (source.isDirectory())
        {
            target.createDirectory();
        }
        else
        {
            target.getParentDirectory().createDirectory();
            source.copyFileTo(target);
        }
    }
}

int countFilesRecursive(const juce::File &root, const juce::String &glob)
{
    if (!root.isDirectory())
        return 0;

    return root.findChildFiles(juce::File::findFiles, true, glob).size();
}
#endif
} // namespace

Utils::Utils() : configLock("__" JucePlugin_Name "ConfigLock__")
{
#if defined(DEBUG) || defined(_DEBUG)
    if (fromHumanReadableVersion(humanReadableVersion(currentStreamingVersion)) !=
        currentStreamingVersion)
    {
        throw std::runtime_error("Invalid version number conversion");
    }
#endif

    createDocumentFolderIfMissing();
#if JUCE_IOS
    juce::Logger::writeToLog("[OB-Xf iOS bootstrap] Utils initialized");
#endif
    resolveFactoryFolderInUse();

    juce::PropertiesFile::Options options;
    options.applicationName = JucePlugin_Name;
    options.storageFormat = juce::PropertiesFile::storeAsXML;
    options.millisecondsBeforeSaving = 2500;
    options.processLock = &configLock;
    config = std::make_unique<juce::PropertiesFile>(
        getDocumentFolder().getChildFile("settings.xml"), options);
    gui_size = config->getIntValue("gui_size", 1);

    // FOR NOW - fix this to be factory in future
    auto tl = (LocationType)config->getIntValue("theme_loc", 1);
    auto tn = config->getValue("theme_name", "Default");
    auto tf = getThemeFolderFor(tl).getChildFile(tn);
    currentTheme = {tl, tn, tf};

    // std::cout << "[Utils::Utils] Current theme: " << currentTheme.toStdString() << std::endl;
    scanAndUpdateThemes();
    rescanPatchTree();

    if (themeLocations.size() > 0 && !currentTheme.file.exists() &&
        currentTheme.locationType != EMBEDDED)
    {
        DBG("Replacing theme with first in list");
        currentTheme = themeLocations[0];
    }
}

Utils::~Utils()
{
    if (config)
        config->saveIfNeeded();
    config = nullptr;
}

juce::File Utils::fsPathToJuceFile(const fs::path &p)
{
#if JUCE_WINDOWS
    return juce::File(juce::String((wchar_t *)p.u16string().c_str()));
#else
    return juce::File(p.u8string());
#endif
}

fs::path Utils::juceFileToFsPath(const juce::File &f)
{
    auto js = f.getFullPathName();
#if JUCE_WINDOWS
    return fs::path(js.toUTF16().getAddress());
#else
    // u8path is deprecated in c++20 but plugininfra builds with -fno-char8_t
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    return fs::path(fs::u8path(js.toUTF8().getAddress()));
#pragma GCC diagnostic pop
#endif
}

juce::File Utils::getSystemFactoryFolder()
{
    auto pt =
        sst::plugininfra::paths::bestLibrarySharedVendorFolderPathFor("Surge Synth Team", "OB-Xf");
    return fsPathToJuceFile(pt);
}

juce::File Utils::getLocalFactoryFolder()
{
    try
    {
        auto pt = sst::plugininfra::paths::bestLibrarySharedVendorFolderPathFor("Surge Synth Team",
                                                                                "OB-Xf", true);
        return fsPathToJuceFile(pt);
    }
    catch (const std::runtime_error &)
    {
        // no home: never a real folder, but follows the user folder so it warns only once
        return getDocumentFolder().getChildFile("Local Factory");
    }
}

juce::File Utils::getDocumentFolder()
{
#if JUCE_WINDOWS
    char *envvar = nullptr;
    size_t sz = 0;
    _dupenv_s(&envvar, &sz, "OBXF_DOCUMENT_FOLDER");
#else
    const char *envvar = std::getenv("OBXF_DOCUMENT_FOLDER");
#endif

    if (envvar != nullptr && envvar != 0)
    {
#if JUCE_WINDOWS
        std::string result(envvar, sz);
        free(envvar);
#else
        std::string result(envvar);
#endif

        return juce::File(result).getChildFile("Surge Synth Team").getChildFile("OB-Xf");
    }

    fs::path path;
    try
    {
        path =
            sst::plugininfra::paths::bestDocumentsVendorFolderPathFor("Surge Synth Team", "OB-Xf");
    }
    catch (const std::runtime_error &e)
    {
        return noHomeFolder(e.what());
    }
    auto folder = fsPathToJuceFile(path);

    if (folder.isSymbolicLink())
    {
        folder = folder.getLinkedTarget();
    }

    return folder;
}

juce::File Utils::getMidiFolderFor(LocationType loc) const
{
    switch (loc)
    {
    case SYSTEM_FACTORY:
        return getSystemFactoryFolder().getChildFile("MIDI Mappings");
    case LOCAL_FACTORY:
        return getLocalFactoryFolder().getChildFile("MIDI Mappings");
    case USER:
    default:
        break;
    }
    return getDocumentFolder().getChildFile("MIDI Mappings");
}

juce::File Utils::getMIDIProgramsFolder() const
{
    return getDocumentFolder().getChildFile("Patches").getChildFile("MIDI Programs");
}

std::vector<juce::File> Utils::getThemeFolders() const
{
    return {getFactoryFolderInUse(), getThemeFolderFor(USER)};
}

juce::File Utils::getThemeFolderFor(LocationType loc) const
{
    switch (loc)
    {
    case SYSTEM_FACTORY:
        return getSystemFactoryFolder().getChildFile("Themes");
    case LOCAL_FACTORY:
        return getLocalFactoryFolder().getChildFile("Themes");
    case USER:
    default:
        break;
    }
    return getDocumentFolder().getChildFile("Themes");
}

Utils::ThemeLocation Utils::getCurrentThemeLocation() const
{
    // DBG(" THEME : " << currentTheme);
    return currentTheme;
}

const std::vector<Utils::ThemeLocation> &Utils::getThemeLocations() const { return themeLocations; }

void Utils::setCurrentThemeLocation(const Utils::ThemeLocation &loc)
{
    currentTheme = loc;

    config->setValue("theme_loc", (int)loc.locationType);
    config->setValue("theme_name", loc.dirName);
    config->setNeedsToBeSaved(true);
}

void Utils::setGuiSize(const int gui_size)
{
    this->gui_size = gui_size;

    config->setValue("gui_size", gui_size);
    config->setNeedsToBeSaved(true);
}

void Utils::scanAndUpdateThemes()
{
    themeLocations.clear();

    // "Default" and "Default Vector" are themes we want to have first in the list.
    // One lives on disk (factory folder), the other is baked into the binary (EMBEDDED).

    static const std::vector<juce::String> pinnedFactoryThemes{"Default", "Default Vector"};

    auto pinnedRank = [](const juce::String &name) -> int {
        auto it = std::find(pinnedFactoryThemes.begin(), pinnedFactoryThemes.end(), name);

        if (it == pinnedFactoryThemes.end())
        {
            return (int)pinnedFactoryThemes.size();
        }

        return (int)std::distance(pinnedFactoryThemes.begin(), it);
    };

    std::vector<ThemeLocation> factoryThemes;

    for (auto &t : {resolvedFactoryLocationType, LocationType::EMBEDDED})
    {
        if (t == LocationType::EMBEDDED)
        {
            factoryThemes.emplace_back(t, embeddedThemeSentinel.getFileName(),
                                       embeddedThemeSentinel);
        }
        else
        {
            auto dir = getThemeFolderFor(t);

            for (const auto &entry :
                 juce::RangedDirectoryIterator(dir, false, "*", juce::File::findDirectories))
            {
                factoryThemes.emplace_back(t, entry.getFile().getFileName(), entry.getFile());
            }
        }
    }

    std::stable_sort(factoryThemes.begin(), factoryThemes.end(),
                     [&pinnedRank](const ThemeLocation &a, const ThemeLocation &b) {
                         auto ra = pinnedRank(a.dirName);
                         auto rb = pinnedRank(b.dirName);

                         if (ra != rb)
                             return ra < rb;

                         return strnatcasecmp(a.dirName.toRawUTF8(), b.dirName.toRawUTF8()) < 0;
                     });

    for (auto &theme : factoryThemes)
    {
        theme.isPinnedDefault = pinnedRank(theme.dirName) < (int)pinnedFactoryThemes.size();
    }

    themeLocations.insert(themeLocations.end(), factoryThemes.begin(), factoryThemes.end());

    std::vector<ThemeLocation> userThemes;
    auto userDir = getThemeFolderFor(LocationType::USER);

    for (const auto &entry :
         juce::RangedDirectoryIterator(userDir, false, "*", juce::File::findDirectories))
    {
        userThemes.emplace_back(LocationType::USER, entry.getFile().getFileName(), entry.getFile());
    }

    std::sort(userThemes.begin(), userThemes.end(),
              [](const ThemeLocation &a, const ThemeLocation &b) {
                  return strnatcasecmp(a.dirName.toRawUTF8(), b.dirName.toRawUTF8()) < 0;
              });

    themeLocations.insert(themeLocations.end(), userThemes.begin(), userThemes.end());
}

bool Utils::loadPatch(const PatchTreeNode::ptr_t &fxpFile)
{
    auto res = loadPatch(fxpFile->file);

    if (res && hostUpdateCallback)
    {
        hostUpdateCallback(fxpFile->index);
    }

    return res;
}
bool Utils::loadPatch(const juce::File &fxpFile)
{
    juce::MemoryBlock mb;

    if (!fxpFile.loadFileAsData(mb))
    {
        return false;
    }

    if (loadMemoryBlockCallback)
    {
        if (!loadMemoryBlockCallback(mb))
        {
            return false;
        }
    }

    currentPatch = fxpFile.getFileName();
    currentPatchFile = fxpFile;

    return true;
}

bool Utils::loadPatch(const juce::File &fxpFile, Program &program)
{
    juce::MemoryBlock mb;

    if (!fxpFile.loadFileAsData(mb))
    {
        return false;
    }

    if (loadMemoryBlockOntoProgramCallback)
    {
        return loadMemoryBlockOntoProgramCallback(mb, program);
    }

    return false;
}

bool Utils::serializeProgramToMemoryBlock(const Program &program, juce::MemoryBlock &out) const
{
    // Build the OB-Xf program XML directly from the supplied Program, mirroring
    // the schema written by StateManager::getProgramStateInformation but without
    // touching the active program or going through any callbacks.
    juce::XmlElement xmlState("OB-Xf");
    xmlState.setAttribute("ob-xf_version", humanReadableVersion(currentStreamingVersion));

    for (const auto &[id, atomicVal] : program.values)
        xmlState.setAttribute(id, static_cast<double>(atomicVal.load()));

    xmlState.setAttribute("programName", program.getName());
    xmlState.setAttribute("author", program.getAuthor());
    xmlState.setAttribute("license", program.getLicense());
    xmlState.setAttribute("category", program.getCategory());
    xmlState.setAttribute("project", program.getProject());

    juce::MemoryBlock xmlChunk;
    juce::AudioProcessor::copyXmlToBinary(xmlState, xmlChunk);

    const size_t totalLen = sizeof(fxProgramSet) + xmlChunk.getSize() - 8;
    out.setSize(totalLen, true);

    auto *set = static_cast<fxProgramSet *>(out.getData());
    set->chunkMagic = fxbName("CcnK");
    set->byteSize = 0;
    set->fxMagic = fxbName("FPCh");
    set->version = fxbSwap(fxbVersionNum);
    set->fxID = fxbName("OBXf");
    set->fxVersion = fxbSwap(fxbVersionNum);
    set->numPrograms = fxbSwap(1);

    program.getName().copyToUTF8(set->name, sizeof(set->name));

    set->chunkSize = fxbSwap(static_cast<int32_t>(xmlChunk.getSize()));
    xmlChunk.copyTo(set->chunk, 0, xmlChunk.getSize());

    return true;
}

bool Utils::serializePatchAsFXPOnto(juce::MemoryBlock &memoryBlock) const
{
    if (getProgramStateInformation)
    {
        juce::MemoryBlock m;

        getProgramStateInformation(m);

        memoryBlock.reset();
        const auto totalLen = sizeof(fxProgramSet) + m.getSize() - 8;
        memoryBlock.setSize(totalLen, true);

        const auto set = static_cast<fxProgramSet *>(memoryBlock.getData());
        set->chunkMagic = fxbName("CcnK");
        set->byteSize = 0;
        set->fxMagic = fxbName("FPCh");
        set->version = fxbSwap(fxbVersionNum);
        set->fxID = fxbName("OBXf");
        set->fxVersion = fxbSwap(fxbVersionNum);

        set->numPrograms = 1;

        if (copyTruncatedProgramNameToFXPBuffer)
            copyTruncatedProgramNameToFXPBuffer(set->name, 28);

        set->chunkSize = fxbSwap(static_cast<int32_t>(m.getSize()));

        m.copyTo(set->chunk, 0, m.getSize());

        return true;
    }

    return false;
}

bool Utils::savePatch(const juce::File &fxpFile)
{
    juce::MemoryBlock memoryBlock;

    if (serializePatchAsFXPOnto(memoryBlock))
    {
        if (!fxpFile.getParentDirectory().createDirectory())
        {
            return false;
        }

        fxpFile.replaceWithData(memoryBlock.getData(), memoryBlock.getSize());
        currentPatch = fxpFile.getFileName();
        currentPatchFile = fxpFile;

        rescanPatchTree();

        return true;
    }
    return false;
}

void Utils::initializePatch() const
{
    if (resetPatchToDefault)
    {
        resetPatchToDefault();
    }

    if (hostUpdateCallback)
    {
        hostUpdateCallback(-1);
    }
}

void Utils::copyPatch()
{
    juce::MemoryBlock mb;

    if (serializePatchAsFXPOnto(mb))
    {
        juce::SystemClipboard::copyTextToClipboard(mb.toBase64Encoding());
    }
}

void Utils::pastePatch()
{
    if (loadMemoryBlockCallback)
    {
        juce::MemoryBlock mb;

        if (mb.fromBase64Encoding(juce::SystemClipboard::getTextFromClipboard()))
        {
            loadMemoryBlockCallback(mb);
        }
    }
}

bool Utils::isPatchInClipboard()
{
    juce::MemoryBlock mb;

    if (!mb.fromBase64Encoding(juce::SystemClipboard::getTextFromClipboard()))
    {
        return false;
    }

    return isMemoryBlockAPatch(mb);
}

bool Utils::isMemoryBlockAPatch(const juce::MemoryBlock &mb)
{
    const void *const data = mb.getData();
    const size_t dataSize = mb.getSize();

    if (dataSize < 28)
    {
        return false;
    }

    if (const fxSet *const set = static_cast<const fxSet *>(data);
        (!compareMagic(set->chunkMagic, "CcnK")) || fxbSwap(set->version) > fxbVersionNum)
    {
        return false;
    }

    return true;
}

void Utils::setDefaultZoomFactor(float f) { config->setValue("default_zoom", f); }
float Utils::getDefaultZoomFactor() const { return config->getDoubleValue("default_zoom", 1.0); }

void Utils::setUseSoftwareRenderer(bool f) { config->setValue("use_sw_rend", f); }
bool Utils::getUseSoftwareRenderer() const { return config->getBoolValue("use_sw_rend", false); }

void Utils::setMenuScaleMode(MenuScaleMode msm)
{
    config->setValue("menu_scale_mode", static_cast<int>(msm));
}

Utils::MenuScaleMode Utils::getMenuScaleMode() const
{
    auto def = MenuScaleMode::WITH_OS;
#if JUCE_MAC
    // On mac the OS scales for you.
    def = MenuScaleMode::DONT;
#endif
#if JUCE_LINUX
    // On linux, the hosts unreliablly report the OS scaling
    def = MenuScaleMode::WITH_PLUGIN;
#endif

    return static_cast<MenuScaleMode>(config->getIntValue("menu_scale_mode", def));
}

void Utils::createDocumentFolderIfMissing()
{
    auto docFolder = getDocumentFolder();

    if (!docFolder.isDirectory())
    {
        docFolder.createDirectory();
    }

    for (const auto &p : {"Patches", "Themes", "MIDI Mappings"})
    {
        auto subFolder = docFolder.getChildFile(p);

        if (!subFolder.isDirectory())
        {
            subFolder.createDirectory();
        }
    }

#if JUCE_IOS
    const auto patchFolder = docFolder.getChildFile("Patches");
    const auto themeFolder = docFolder.getChildFile("Themes");

    const auto hasUserPatches =
        !patchFolder.findChildFiles(juce::File::findFiles, true, "*.fxp").isEmpty();
    const auto hasUserThemes =
        !themeFolder.findChildFiles(juce::File::findFiles, true, "theme.xml").isEmpty();

    const auto currentApplication =
        juce::File::getSpecialLocation(juce::File::currentApplicationFile);
    const auto appBundleDir = currentApplication.hasFileExtension("app")
                                  ? currentApplication
                                  : currentApplication.getParentDirectory();
    const auto appResourcesDir = appBundleDir.getChildFile("Resources");
    const auto bundlePatchFolder = appBundleDir.getChildFile("Patches");
    const auto resourcesPatchFolder = appResourcesDir.getChildFile("Patches");

    const auto bundleFxpCountBefore = countFilesRecursive(bundlePatchFolder, "*.fxp");
    const auto resourcesFxpCountBefore = countFilesRecursive(resourcesPatchFolder, "*.fxp");
    const auto documentFxpCountBefore = countFilesRecursive(patchFolder, "*.fxp");

    juce::Logger::writeToLog(
        "[OB-Xf iOS bootstrap] bundle patch path: " + bundlePatchFolder.getFullPathName() +
        " exists=" + juce::String((int)bundlePatchFolder.exists()));
    juce::Logger::writeToLog(
        "[OB-Xf iOS bootstrap] resources patch path: " + resourcesPatchFolder.getFullPathName() +
        " exists=" + juce::String((int)resourcesPatchFolder.exists()));
    juce::Logger::writeToLog(
        "[OB-Xf iOS bootstrap] document patch path: " + patchFolder.getFullPathName() +
        " exists=" + juce::String((int)patchFolder.exists()));
    juce::Logger::writeToLog("[OB-Xf iOS bootstrap] .fxp counts before copy - bundle=" +
                             juce::String(bundleFxpCountBefore) +
                             " resources=" + juce::String(resourcesFxpCountBefore) +
                             " documents=" + juce::String(documentFxpCountBefore) +
                             " hasUserPatches=" + juce::String(hasUserPatches ? "true" : "false"));

    if (!hasUserPatches)
    {
        copyDirectoryContents(appBundleDir.getChildFile("Patches"), patchFolder);
        copyDirectoryContents(appResourcesDir.getChildFile("Patches"), patchFolder);
    }

    if (!hasUserThemes)
    {
        copyDirectoryContents(appBundleDir.getChildFile("Themes"), themeFolder);
        copyDirectoryContents(appResourcesDir.getChildFile("Themes"), themeFolder);
    }

    juce::Logger::writeToLog("[OB-Xf iOS bootstrap] .fxp count after copy - documents=" +
                             juce::String(countFilesRecursive(patchFolder, "*.fxp")));
#endif
}

void Utils::resolveFactoryFolderInUse()
{
    auto dL = getLocalFactoryFolder();

    if (dL.isDirectory())
    {
        DBG("Using local factory folder");
        resolvedFactoryLocationType = LOCAL_FACTORY;
        return;
    }

    auto dS = getSystemFactoryFolder();

    if (!dS.isDirectory())
    {
        DBG("Using system factory folder, but it's not there");
    }
    resolvedFactoryLocationType = SYSTEM_FACTORY;
}

juce::File Utils::getFactoryFolderInUse() const
{
    if (resolvedFactoryLocationType == LOCAL_FACTORY)
    {
        return getLocalFactoryFolder();
    }

    return getSystemFactoryFolder();
}

// patch management new code

juce::File Utils::getPatchFolderFor(LocationType loc)
{
    switch (loc)
    {
    case SYSTEM_FACTORY:
        return getSystemFactoryFolder().getChildFile("Patches");
    case LOCAL_FACTORY:
        return getLocalFactoryFolder().getChildFile("Patches");
    case USER:
    default:
        break;
    }
    return getDocumentFolder().getChildFile("Patches");
}

void Utils::rescanPatchTree()
{
    patchesAsLinearList.clear();
    lastFactoryPatch = 0;
    firstMidiProgram = -1;
    numMidiPrograms = -1;

    patchRoot = std::make_shared<PatchTreeNode>();
    patchRoot->isFolder = true;
    patchRoot->children.clear();
    patchRoot->displayName = "root";
    patchRoot->locationType = LocationType::EMBEDDED;

    for (auto &f : {SYSTEM_FACTORY, LOCAL_FACTORY, USER})
    {
        auto fl = getPatchFolderFor(f);
        if (fl.isDirectory())
        {
            PatchTreeNode::ptr_t pt = std::make_shared<PatchTreeNode>();
            pt->isFolder = true;
            pt->locationType = f;
            pt->displayName = "Root";
            scanPatchFolderInto(pt, f, fl);
            patchRoot->children.push_back(std::move(pt));
        }
    }

    auto applyRec = [](PatchTreeNode::ptr_t node,
                       const std::function<bool(const PatchTreeNode::ptr_t &)> &f,
                       auto &&self) -> void {
        if (!f(node))
        {
            for (auto &child : node->children)
            {
                self(child, f, self);
            }
        }
    };

    int idx{0};
    // First index every root note
    applyRec(
        patchRoot,
        [this, &idx](auto node) -> bool {
            if (!node->isFolder)
            {
                node->index = idx++;
                if (node->locationType == LocationType::SYSTEM_FACTORY ||
                    node->locationType == LocationType::LOCAL_FACTORY)
                    lastFactoryPatch = idx;
                return true;
            }
            return false;
        },
        applyRec);

    // Now we need to know the total range of all my children, recursively.
    // This is like an AP CS test. Wonder if I can get it right first time?
    // (Answer: I did! Yay!)
    auto childRange = [](const PatchTreeNode::ptr_t &node, auto &&self) -> void {
        if (!node->isFolder)
        {
            node->childRange = {node->index, node->index};
        }
        else
        {
            int start{std::numeric_limits<int>::max()};
            int end{std::numeric_limits<int>::min()};
            for (auto &c : node->children)
            {
                if (!c->isFolder)
                    node->nonFolderChildIndices.push_back(c->index);
                self(c, self);
                auto [lo, hi] = c->childRange;
                start = std::min(lo, start);
                end = std::max(hi, end);
            }
            node->childRange = {start, end};
        }
    };
    childRange(patchRoot, childRange);

    auto idxInParent = [](const PatchTreeNode::ptr_t node, auto &&self) -> void {
        int idx{0};
        for (auto &c : node->children)
        {
            if (c->isFolder)
            {
                self(c, self);
            }
            else
            {
                c->indexInParent = idx++;
            }
        }
    };
    idxInParent(patchRoot, idxInParent);

    int midiFolderIdx{0}; // so that we know where the first patch in MIDI Programs folder is

    // Finally collect just the root nodes into a linear list copy
    applyRec(
        patchRoot,
        [this, &midiFolderIdx](auto node) -> bool {
            if (node->isFolder)
            {
                // an empty folder's childRange is {INT_MAX, INT_MIN}
                if (midiFolderIdx == 0 && node->locationType == LocationType::USER &&
                    node->displayName.compare("MIDI Programs") == 0 &&
                    node->childRange.first <= node->childRange.second)
                {
                    numMidiPrograms = node->childRange.second - node->childRange.first + 1;
                    midiFolderIdx = 1;
                }
            }
            else
            {
                if (midiFolderIdx == 1)
                {
                    firstMidiProgram = node->index;
                    midiFolderIdx = -1;
                }

                patchesAsLinearList.push_back(node);

                return true;
            }

            return false;
        },
        applyRec);

    patchRoot->print();
}

void Utils::scanPatchFolderInto(const PatchTreeNode::ptr_t &parent, LocationType lt,
                                juce::File &folder)
{
    for (auto &kid : folder.findChildFiles(juce::File::findFilesAndDirectories, false))
    {
        if (kid.isDirectory())
        {
            PatchTreeNode::ptr_t pt = std::make_shared<PatchTreeNode>();
            pt->parent = parent;
            pt->locationType = lt;
            pt->displayName = kid.getFileName();
            pt->isFolder = true;
            parent->children.push_back(std::move(pt));
            scanPatchFolderInto(parent->children.back(), lt, kid);
        }
        if (kid.getFileExtension().toLowerCase() == ".fxp")
        {
            PatchTreeNode::ptr_t pt = std::make_shared<PatchTreeNode>();
            pt->parent = parent;
            pt->locationType = lt;
            pt->displayName = kid.getFileNameWithoutExtension();
            pt->isFolder = false;
            pt->file = kid;
            parent->children.push_back(std::move(pt));
        }
    }

    // TODO sort
    std::sort(parent->children.begin(), parent->children.end(), [](const auto &a, const auto &b) {
        if (a->locationType != b->locationType)
            return (int)a->locationType < (int)b->locationType;
        if (a->isFolder != b->isFolder)
            return a->isFolder;

        return strnatcasecmp(a->displayName.toRawUTF8(), b->displayName.toRawUTF8()) < 0;
    });
}

void Utils::setDefaultPatch(const juce::String &a)
{
    config->setValue("default_patch", a);
    config->setNeedsToBeSaved(true);
}

juce::String Utils::getDefaultPatch() const
{
    return config->getValue("default_patch", "A Modern Day Warrior");
}

void Utils::setLastPatchAuthor(const juce::String &a)
{
    config->setValue("last_patch_author", a);
    config->setNeedsToBeSaved(true);
}

juce::String Utils::getLastPatchAuthor() const
{
    return config->getValue("last_patch_author", "Author Unknown");
}

void Utils::setLastPatchLicense(const juce::String &a)
{
    config->setValue("last_patch_license", a);
    config->setNeedsToBeSaved(true);
}

juce::String Utils::getLastPatchLicense() const
{
    return config->getValue("last_patch_license", "CC0");
}
