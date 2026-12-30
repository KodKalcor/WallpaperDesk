"""Create a self-contained Xcode source project without storing user signing data."""
import json
import plistlib
import re
import struct
from xml.etree import ElementTree as ET

from release_zip import examples, files, package, root, version

project = "WallpaperDesk.xcodeproj"
info = "platforms/ios/Info.plist"
privacy = "platforms/ios/PrivacyInfo.xcprivacy"
assets = "platforms/ios/Assets.xcassets"
icon = assets + "/AppIcon.appiconset"
sources = {
    "src": "core playlist deck plan update upscale",
    "platforms/posix": "options local release export",
    "platforms/apple": "album native stage net updates avexport",
    "platforms/ios": "main editor files share enlarge",
}
code = [f"{folder}/{name}.c" for folder, names in sources.items() for name in names.split()]
headers = [p[:-1] + "h" for p in code if (root / (p[:-1] + "h")).exists()]
headers += ["src/update_public.h", "platforms/ios/mobile.h", "platforms/ios/Build.h"]
data = examples() | files(*code, *headers[:-1], privacy, "LICENSE", assets + "/Contents.json",
                          icon + "/Contents.json", icon + "/AppIcon.png")
data[info] = (root / (info + ".in")).read_bytes().replace(b"@PROJECT_VERSION@", version.encode())
data[headers[-1]] = f'#define WD_VERSION "{version}"\n#define WD_IOS 1\n'.encode()
data["README.md"] = (root / "docs" / "20-ios.md").read_bytes().replace(
    b"../README.md", b"https://github.com/KodKalcor/WallpaperDesk").replace(
    b"](README.md)", b"](https://github.com/KodKalcor/WallpaperDesk/tree/main/docs)")

plist = plistlib.loads(data[info])
if plist["CFBundleShortVersionString"] != version or plist["WDDeveloper"] != "KodKalcor" or \
        plist["WDPublisher"] != "VARNETH INTERACTIVE" or plistlib.loads(data[privacy])["NSPrivacyTracking"]:
    raise ValueError("Check version and application metadata")
name = json.loads(data[icon + "/Contents.json"])["images"][0]["filename"]
if struct.unpack_from(">IIBB", data[f"{icon}/{name}"], 16) != (1024, 1024, 8, 2):
    raise ValueError("Invalid app icon")
objects = {}


def add(isa, **properties):
    key = f"A{len(objects) + 1:023X}"
    objects[key] = {"isa": isa, **properties}
    return key


def reference(path, kind, tree="<group>"):
    return add("PBXFileReference", lastKnownFileType=kind, path=path, sourceTree=tree)


def group(name, children):
    return add("PBXGroup", name=name, sourceTree="<group>", children=children)


def phase(kind, refs):
    return add(f"PBX{kind}BuildPhase", buildActionMask=2147483647,
               files=[add("PBXBuildFile", fileRef=f) for f in refs], runOnlyForDeploymentPostprocessing=0)


def configuration_list(**common):
    configs = []
    for mode in ("Debug", "Release"):
        settings = dict(common)
        settings["GCC_OPTIMIZATION_LEVEL"] = "0" if mode == "Debug" else "s"
        settings["DEBUG_INFORMATION_FORMAT"] = "dwarf" if mode == "Debug" else "dwarf-with-dsym"
        configs.append(add("XCBuildConfiguration", name=mode, buildSettings=settings))
    return add("XCConfigurationList", buildConfigurations=configs, defaultConfigurationIsVisible=0,
               defaultConfigurationName="Release")


units = [reference(p, "sourcecode.c.c") for p in code]
includes = [reference(p, "sourcecode.c.h") for p in headers]
resources = [reference("examples", "folder"), reference(assets, "folder.assetcatalog"),
             reference(privacy, "text.xml"), reference("LICENSE", "text")]
frameworks = [reference(f"System/Library/Frameworks/{x}.framework", "wrapper.framework", "SDKROOT")
              for x in ["Foundation", "UIKit", "UniformTypeIdentifiers", "CoreGraphics",
                      "ImageIO", "AVFoundation", "QuartzCore", "Security", "CoreMedia", "CoreVideo"]]
product = add("PBXFileReference", explicitFileType="wrapper.application", includeInIndex=0,
              path="WallpaperDesk.app", sourceTree="BUILT_PRODUCTS_DIR")
tree = group("WallpaperDesk", [group("Sources", units + includes),
                               group("Resources", resources + [reference(info, "text.plist.xml")]),
                               group("Frameworks", frameworks), group("Products", [product])])
project_config = configuration_list(SDKROOT="iphoneos", IPHONEOS_DEPLOYMENT_TARGET="16.0",
                                    GCC_C_LANGUAGE_STANDARD="c23", CLANG_ENABLE_MODULES="YES", OTHER_CFLAGS=["$(inherited)", "-fblocks"],
                                    ENABLE_STRICT_OBJC_MSGSEND="YES")
target_config = configuration_list(
    PRODUCT_NAME="WallpaperDesk", PRODUCT_BUNDLE_IDENTIFIER="io.github.kodkalcor.wallpaperdesk",
    MARKETING_VERSION=version, CURRENT_PROJECT_VERSION=version,
    INFOPLIST_FILE=info, GCC_PREFIX_HEADER=headers[-1], GENERATE_INFOPLIST_FILE="NO",
    HEADER_SEARCH_PATHS=["$(SRCROOT)/" + d for d in sources], TARGETED_DEVICE_FAMILY="1,2",
    SUPPORTED_PLATFORMS="iphoneos iphonesimulator", SUPPORTS_MACCATALYST="NO",
    ASSETCATALOG_COMPILER_APPICON_NAME="AppIcon", CODE_SIGN_STYLE="Automatic",
    LD_RUNPATH_SEARCH_PATHS=["$(inherited)", "@executable_path/Frameworks"])
target = add("PBXNativeTarget", name="WallpaperDesk", productName="WallpaperDesk",
             productType="com.apple.product-type.application", productReference=product,
             buildConfigurationList=target_config, buildRules=[], dependencies=[],
             buildPhases=[phase("Sources", units), phase("Frameworks", frameworks), phase("Resources", resources)])
root_object = add("PBXProject", buildConfigurationList=project_config, compatibilityVersion="Xcode 14.0",
                  developmentRegion="ru", knownRegions=["ru", "Base"], hasScannedForEncodings=0,
                  mainGroup=tree, productRefGroup=objects[tree]["children"][-1], projectDirPath="",
                  projectRoot="", targets=[target], attributes={"ORGANIZATIONNAME": "KodKalcor"})


def encode(value, depth=0):
    """Emit the OpenStep property list syntax Xcode uses for project.pbxproj."""
    pad = "\t" * depth
    if isinstance(value, dict):
        lines = [f"{pad}\t{k} = {encode(v, depth+1)};\n" for k, v in value.items()]
        return "{\n" + "".join(lines) + pad + "}"
    if isinstance(value, list):
        return "(\n" + "".join(f"{pad}\t{encode(v, depth+1)},\n" for v in value) + pad + ")"
    if isinstance(value, int) or re.fullmatch(r"[a-zA-Z0-9_]+", value):
        return str(value)
    return json.dumps(value, ensure_ascii=False)


pbx = dict(archiveVersion=1, classes={}, objectVersion=56, objects=objects, rootObject=root_object)
data[project + "/project.pbxproj"] = ("// !$*UTF8*$!\n" + encode(pbx) + "\n").encode()
ref = (f'<BuildableReference BuildableIdentifier="primary" BlueprintIdentifier="{target}" '
       f'BuildableName="WallpaperDesk.app" BlueprintName="WallpaperDesk" ReferencedContainer="container:{project}"/>')
scheme = f"""<?xml version="1.0" encoding="UTF-8"?>
<Scheme version="1.7">
  <BuildAction parallelizeBuildables="YES" buildImplicitDependencies="YES">
    <BuildActionEntries>
      <BuildActionEntry buildForTesting="YES" buildForRunning="YES" buildForProfiling="YES"
         buildForArchiving="YES" buildForAnalyzing="YES">{ref}</BuildActionEntry>
    </BuildActionEntries>
  </BuildAction>
  <TestAction buildConfiguration="Debug"><Testables/></TestAction>
  <LaunchAction buildConfiguration="Debug" selectedDebuggerIdentifier="Xcode.DebuggerFoundation.Debugger.LLDB"
         selectedLauncherIdentifier="Xcode.DebuggerFoundation.Launcher.LLDB" launchStyle="0">
    <BuildableProductRunnable runnableDebuggingMode="0">{ref}</BuildableProductRunnable>
  </LaunchAction>
  <ProfileAction buildConfiguration="Release">
    <BuildableProductRunnable runnableDebuggingMode="0">{ref}</BuildableProductRunnable>
  </ProfileAction>
  <AnalyzeAction buildConfiguration="Debug"/>
  <ArchiveAction buildConfiguration="Release" revealArchiveInOrganizer="YES"/>
</Scheme>
"""
ET.fromstring(scheme)
data[project + "/xcshareddata/xcschemes/WallpaperDesk.xcscheme"] = scheme.encode()
for entry in objects.values():
    if entry["isa"] == "PBXFileReference" and entry["sourceTree"] == "<group>":
        path = entry["path"]
        if path not in data and not any(p.startswith(path + "/") for p in data):
            raise ValueError(f"Unresolved project file {path}")
package("ios-source", data)
