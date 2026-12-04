// Independent SDK peer for the Guipper -> NDI -> Guipper smoke test.
#include <Processing.NDI.Lib.h>
#include <chrono>
#include <csignal>
#include <iostream>
#include <string>

namespace { volatile std::sig_atomic_t stopped = 0; void stop(int) { stopped = 1; } }
int main(int argc, char **argv) {
    if (argc != 3 || !NDIlib_initialize()) return 1;
    std::signal(SIGTERM, stop);
    std::signal(SIGINT, stop);
    NDIlib_find_create_t discovery;
    discovery.show_local_sources = true;
    auto finder = NDIlib_find_create_v2(&discovery);
    NDIlib_send_create_t output;
    output.p_ndi_name = argv[2]; output.clock_video = output.clock_audio = false;
    auto sender = NDIlib_send_create(&output);
    NDIlib_recv_instance_t receiver = nullptr;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(25);
    unsigned frames = 0;
    while (!stopped && finder && sender && std::chrono::steady_clock::now() < deadline) {
        if (!receiver) {
            NDIlib_find_wait_for_sources(finder, 100);
            uint32_t count = 0;
            const auto *sources = NDIlib_find_get_current_sources(finder, &count);
            for (uint32_t i = 0; i < count; ++i) {
                if (std::string(sources[i].p_ndi_name).find("(" + std::string(argv[1]) + ")") == std::string::npos) continue;
                NDIlib_recv_create_v3_t input;
                input.source_to_connect_to = sources[i];
                input.color_format = NDIlib_recv_color_format_RGBX_RGBA;
                input.allow_video_fields = false;
                receiver = NDIlib_recv_create_v3(&input);
                std::cout << "Connected: " << sources[i].p_ndi_name << std::endl;
                break;
            }
            continue;
        }
        NDIlib_video_frame_v2_t video;
        if (NDIlib_recv_capture_v2(receiver, &video, nullptr, nullptr, 100) != NDIlib_frame_type_video) continue;
        NDIlib_send_send_video_v2(sender, &video);
        NDIlib_recv_free_video_v2(receiver, &video);
        ++frames;
    }
    if (receiver) NDIlib_recv_destroy(receiver);
    if (sender) NDIlib_send_destroy(sender);
    if (finder) NDIlib_find_destroy(finder);
    NDIlib_destroy();
    std::cout << "Relayed frames: " << frames << std::endl;
    return frames >= 30 ? 0 : 1;
}
