// Webcam V4L2: só a criada para o MultiDisplay é escolhida, sem abrir as da pessoa.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include <gtest/gtest.h>

#include "loopback.hpp"

using namespace md;

TEST(LoopbackCamera, EscolhePeloNomeSemAbrirAsOutras) {
    std::string folder = std::filesystem::temp_directory_path() / "multidisplay-XXXXXX";
    ASSERT_NE(mkdtemp(folder.data()), nullptr);
    const std::filesystem::path registry = folder;
    const auto add = [&](const char* device, const char* name) {
        std::filesystem::create_directory(registry / device);
        std::ofstream(registry / device / "name") << name << '\n';
    };
    EXPECT_EQ(LoopbackCamera::find(LoopbackCamera::kLabel, registry / "ausente"), "");
    add("video0", "HD Webcam");
    add("video7", "OBS Virtual Camera");
    EXPECT_EQ(LoopbackCamera::find(LoopbackCamera::kLabel, registry), "");
    add("video9", "MultiDisplay Camera");
    add("video10", "MultiDisplay Camera 2");
    EXPECT_EQ(LoopbackCamera::find(LoopbackCamera::kLabel, registry), "/dev/video9");
    EXPECT_EQ(LoopbackCamera::find("MultiDisplay Camera 2", registry), "/dev/video10");
    EXPECT_EQ(LoopbackCamera::find("MultiDisplay Camera 3", registry), "");
    std::filesystem::remove_all(registry);
}
