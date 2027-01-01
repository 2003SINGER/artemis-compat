// X55 platform unified FPS HUD writer for the Artemis compat host drive.
// Enables only when x55-run exports X55_FPS_SHM. The platform overlay draws
// the HUD; this class only publishes the +16 presented count after SDL_GL_SwapWindow.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

class X55FpsShmWriter {
    uint8_t *base_ = nullptr;
    uint64_t presented_ = 0;

public:
    X55FpsShmWriter() {
        const char *path = std::getenv("X55_FPS_SHM");
        if (!path || !*path) return;
        int fd = ::open(path, O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            std::fprintf(stderr, "x55-fps-shm: disabled (open %s failed)\n", path);
            return;
        }
        struct stat st {};
        if (::fstat(fd, &st) != 0 || st.st_size < 64) {
            std::fprintf(stderr, "x55-fps-shm: disabled (bad %s size %lld)\n",
                         path, static_cast<long long>(st.st_size));
            ::close(fd);
            return;
        }
        void *p = ::mmap(nullptr, 64, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        ::close(fd);
        if (p == MAP_FAILED) {
            std::fprintf(stderr, "x55-fps-shm: disabled (mmap %s failed)\n", path);
            return;
        }
        base_ = static_cast<uint8_t *>(p);
        // One-time header init (magic last). Layout authority: x55-platform-v1/x55platform/fps_hud.py.
        std::memset(base_, 0, 64);
        const uint16_t version = 1, header_size = 64;
        const uint32_t pid = static_cast<uint32_t>(::getpid());
        const uint32_t engine_id = 4;  // Artemis
        const uint32_t flags = 1;      // active
        const uint32_t magic = 0x31535046u; // "FPS1" little-endian
        std::memcpy(base_ + 4, &version, sizeof(version));
        std::memcpy(base_ + 6, &header_size, sizeof(header_size));
        std::memcpy(base_ + 8, &pid, sizeof(pid));
        std::memcpy(base_ + 12, &engine_id, sizeof(engine_id));
        std::memcpy(base_ + 56, &flags, sizeof(flags));
        __atomic_thread_fence(__ATOMIC_RELEASE);
        std::memcpy(base_ + 0, &magic, sizeof(magic));
    }

    X55FpsShmWriter(const X55FpsShmWriter &) = delete;
    X55FpsShmWriter &operator=(const X55FpsShmWriter &) = delete;

    ~X55FpsShmWriter() {
        if (base_) ::munmap(base_, 64);
    }

    // Call exactly once after SDL_GL_SwapWindow returns. Reuse/idle-skip ticks do not call.
    void note_presented() {
        if (!base_) return;
        ++presented_;
        __atomic_store_n(reinterpret_cast<uint64_t *>(base_ + 16), presented_, __ATOMIC_RELEASE);
    }

    // Optional host-loop diagnostic (+24); the platform HUD does not display this.
    void set_host_ticks(uint64_t ticks) {
        if (!base_) return;
        __atomic_store_n(reinterpret_cast<uint64_t *>(base_ + 24), ticks, __ATOMIC_RELAXED);
    }
};
