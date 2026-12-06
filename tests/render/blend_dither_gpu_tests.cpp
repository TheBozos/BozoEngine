// SPDX-License-Identifier: MIT
// Material::blendDither: a slow fade drawn a pass a frame, Cd x (1 - 6 / 128) over a dark grey (byte 10). Rounded to
// nearest by the 8-bit target no pass changes it (10 x 6 / 128 is under half a level); rounded on the threshold moving a
// pass it dims as the exact product does, 16 passes to about 4.6, and stays even. Hidden video-only window.
#include "bozo/render/gl.h"
#include "bozo/render/renderer.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
using namespace bozo::render;
int main()
{
    if (!SDL_Init(SDL_INIT_VIDEO))
        return 1;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    auto *window = SDL_CreateWindow("Bozo blend dither tests", 64, 48, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!window)
        return 1;
    const auto context = SDL_GL_CreateContext(window);
    if (!context || !gl::load([](const char *s) { return reinterpret_cast<void *>(SDL_GL_GetProcAddress(s)); }))
        return 1;
    auto &r = Renderer::instance();
    r.setEnabled(true);
    r.setPresentsAlone(true);
    r.setClearColour(0);
    const Screen screen{0, 0, 64, 48};
    const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    Material plain;
    plain.textured = false;
    plain.depthTest = false;
    plain.depthWrite = false;
    plain.blend = Material::Blend::Opaque;
    // The fade: (0 - Cd) x FIX 6 / 128 + Cd, a pass a frame.
    Material fade = plain;
    fade.gsBlend = true;
    fade.blendA = 2, fade.blendB = 1, fade.blendC = 2, fade.blendD = 1, fade.blendFix = 6;
    const auto quad = [&](const Material &m, uint32_t colour) {
        const float xy[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
        Vertex v[6];
        for (unsigned i = 0; i < 6; ++i)
        {
            v[i].x = xy[i][0] * 64;
            v[i].y = xy[i][1] * 48;
            v[i].z = 0;
            v[i].u = xy[i][0];
            v[i].v = xy[i][1];
            v[i].rgba = colour;
        }
        r.draw(m, id, v, 6);
    };
    // The grey (0x05: byte 10), then 16 fade passes (dithered: the phase a pass, as a port gives its frame count).
    const auto picture = [&](int passes, bool dither) {
        r.beginFrame(screen);
        quad(plain, 0x80050505u);
        for (int i = 0; i < passes; ++i)
        {
            Material m = fade;
            m.blendDither = dither ? static_cast<uint8_t>(1 + i % 16) : 0;
            quad(m, 0x80000000u);
        }
        r.endFrame();
        std::vector<uint32_t> rgba;
        std::atomic<bool> done{false}, read{false};
        std::thread reader([&] {
            read = r.readPicture(0, 0, 64, 48, 64, 48, rgba, 2000);
            done = true;
        });
        for (int presents = 0; !done && presents < 400; ++presents)
        {
            gl::api().Viewport(0, 0, 64, 48);
            r.present(0, 0, 64, 48);
            SDL_GL_SwapWindow(window);
            SDL_Delay(5);
        }
        reader.join();
        if (!read || rgba.empty())
            return -1;
        for (uint32_t p : rgba) // the same at every pixel, or -2
            if ((p & 0xffu) != (rgba[0] & 0xffu))
                return -2;
        return static_cast<int>(rgba[0] & 0xffu);
    };
    unsigned failures = 0;
    picture(0, false); // the first read waits for a present that shows a frame: one before it
    const int grey = picture(0, false), nearest = picture(16, false), dithered = picture(16, true);
    // Exactly: 10 x (122 / 128)^16 = 4.6. Rounded to nearest, 10 x 6 / 128 < 0.5: no pass changes the grey.
    if (grey < 0 || nearest < 0 || dithered < 0)
    {
        std::printf("FAIL no picture read back, or an uneven one (%d, %d, %d)\n", grey, nearest, dithered);
        ++failures;
    }
    else
    {
        if (grey != 10 || nearest != grey)
        {
            std::printf("FAIL rounded to nearest: %d from %d (expected the grey, 10, kept)\n", nearest, grey);
            ++failures;
        }
        if (dithered < 3 || dithered > 6)
        {
            std::printf("FAIL dithered: %d from %d (expected about 4.6, the exact fade)\n", dithered, grey);
            ++failures;
        }
    }
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    if (failures)
        std::printf("%u failures\n", failures);
    else
        std::printf("blend dither: ok (grey %d, rounded to nearest %d, dithered %d)\n", grey, nearest, dithered);
    return failures ? 1 : 0;
}
