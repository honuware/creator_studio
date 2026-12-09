from conan import ConanFile
from conan.tools.cmake import CMakeToolchain


# GoogleTest is the only third-party C++ library. Qt is deliberately not a Conan
# dependency, exactly as in video_library: ConanCenter's Qt recipe is
# source-only and its multimedia build lacks the FFmpeg backend the creator app
# will need. gtest is pinned to the version knottyyoga and video_library use,
# so it is already in this machine's Conan cache.
class ObsProbeRecipe(ConanFile):
    settings = "os", "compiler", "build_type", "arch"
    generators = "CMakeDeps"

    def requirements(self):
        self.requires("gtest/1.12.1")

    def generate(self):
        # No CMakeUserPresets.json: Conan's would add a "conan-debug" preset
        # to Visual Studio's list, without Qt6_ROOT, and Visual Studio picks
        # it when it has no configuration remembered. CMakePresets.json's
        # x64-Debug is the only one to use.
        toolchain = CMakeToolchain(self)
        toolchain.user_presets_path = False
        toolchain.generate()
