// SPDX-License-Identifier: GPL-3.0-or-later
// Included by the pinned FoamWin blockMeshCreate.C.
#include <cstdio>
#include <cstdlib>

// Avoid the Windows header macros colliding with Foam identifiers.
extern "C" __declspec(dllimport) void __stdcall Sleep(unsigned long);

namespace {
class BackgroundPreview {
public:
    BackgroundPreview() {
        if (std::getenv("FS26_BLOCK_MESH_PREVIEW"))
            stream_ = std::fopen("meshPreview/live/background.raw", "wb");
    }

    ~BackgroundPreview() {
        if (stream_) std::fclose(stream_);
    }

    explicit operator bool() const { return stream_ != nullptr; }

    void append(const Foam::pointField& points, const Foam::face& face, Foam::label count) {
        float record[13]{};
        record[0] = count;
        for (Foam::label vertex = 0; vertex < count; ++vertex)
            for (Foam::label axis = 0; axis < 3; ++axis)
                record[1 + 3 * vertex + axis] = points[face[vertex]][axis];
        if (std::fwrite(record, sizeof(record), 1, stream_) != 1) return;
        ++faces_;
        if (waiting_ && faces_ <= 9000 && faces_ % 1500 == 0) {
            std::fflush(stream_);
            // Canvas acknowledgement is optional. Bound the wait if the view is hidden or closed.
            for (int attempt = 0; attempt < 30; ++attempt) {
                if (auto* read = std::fopen("meshPreview/live/background.seen", "rb")) {
                    int seen = 0;
                    const bool ready = std::fscanf(read, "%d", &seen) == 1 && seen >= faces_;
                    std::fclose(read);
                    if (ready) return;
                }
                ::Sleep(4);
            }
            waiting_ = false;
        }
    }

private:
    std::FILE* stream_ = nullptr;
    int faces_ = 0;
    bool waiting_ = true;
};
}
