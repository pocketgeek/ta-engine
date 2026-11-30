#pragma once

// Movie decoder: Total Annihilation's movies are Smacker files (Data/1.zrb .. 5.zrb:
// the logo, the intro, the campaign endings and the credits). Smacker is proprietary
// (RAD Game Tools / smackw32.dll); this uses FFmpeg's clean-room decoders through
// libavformat / libavcodec (the vendored build, third_party/ffmpeg-bink, also carries
// Bink), picking the codec the container names.
//
// Built with real decoding only when TA_HAVE_FFMPEG is defined (FFmpeg found at
// configure time). Otherwise every open() fails and the movie is skipped. The header
// pulls in no FFmpeg types (pimpl), so it compiles either way.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ta::video {

class Movie {
public:
    Movie();
    ~Movie();
    Movie(const Movie&) = delete;
    Movie& operator=(const Movie&) = delete;
    Movie(Movie&&) noexcept;
    Movie& operator=(Movie&&) noexcept;

    // True only when this build has FFmpeg compiled in.
    static bool available();

    // Open an in-memory movie. Returns false if unavailable, unreadable, or without
    // a video stream FFmpeg can decode. The buffer is taken by value (moved) and kept for the
    // lifetime of the decoder (FFmpeg demuxes from it in place).
    bool open(std::vector<uint8_t> data);
    bool isOpen() const;
    void close();

    int width() const;
    int height() const;
    // A pixel's width over its height (the stream's sample aspect ratio; 1 when it
    // has none). TA's Smacker movies 1..4.zrb are 640x240 with the Y-interlaced flag
    // (header flags 0x2): FFmpeg gives them 1:2, shown at 640x480 (4:3).
    double pixelAspect() const;
    double fps() const;   // frames per second (from the stream)
    // Total frames, or 0 if the container does not say. Lets a caller drive
    // playback position from something other than wall-clock -- the loading
    // screen ties it to load progress, so a fast load still shows the whole clip
    // instead of its first second.
    int frameCount() const;

    // Decode the next frame into `rgba` (resized to width*height*4, RGBA8888).
    // Returns false at end-of-stream (call rewind() to loop). Audio packets demuxed
    // along the way are decoded into the audio buffer (see drainAudio).
    bool nextFrame(std::vector<uint8_t>& rgba);

    // Audio (if the clip has an audio stream and FFmpeg is present). Decoded to
    // interleaved signed-16 PCM at the source rate/channel count. 0 => no audio.
    int audioRate() const;
    int audioChannels() const;
    // Move any audio decoded so far (during nextFrame) out into `pcm` (appended).
    // Feed it to an SDL audio queue to play the clip's sound alongside the video.
    void drainAudio(std::vector<uint8_t>& pcm);

    // Seek back to the first frame (for looping the hover-idle clip).
    void rewind();

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

}  // namespace ta::video
