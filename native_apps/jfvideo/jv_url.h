/*
 * jv_url.h — the video client's endpoint builders: lists, detail, the MPEG
 * stream, the SRT subtitle, playback reports and the encoding-job cleanup.
 * Same contract as jf_url.h: a NUL-terminated string in `out`, its length
 * returned, or -1 when it does not fit `cap` or an id is not 32 hex digits.
 * The generic half (encoding, ids, views, scope, session id) is jf_shared/jf_url.h.
 *
 * Burn-in subtitles (SubtitleMethod=Encode) switch the server's output to
 * mpeg2video, which pl_mpeg cannot decode, so subtitles are fetched as SRT
 * and drawn on the device; the first SRT fetch per item can take ~110 s
 * (the server extracts every embedded track) [measured, Jellyfin 12.1], so it
 * is asynchronous and playback starts without subtitles.  The RW20 decodes the
 * same MPEG-1/MP2 stream with libavcodec (vid_dec_lavc); the Pi non-hw path still uses pl_mpeg.
 *
 * The token is NOT here: it travels only in the Authorization header, and the
 * server refuses it in a query.  The DeviceId in a stream URL names the device
 * so the encoding job can be found and deleted again; it is percent-encoded.
 *
 * Time is milliseconds at this interface and 100 ns ticks on the wire.
 */

#ifndef ARCA_JV_URL_H
#define ARCA_JV_URL_H

#include "jf_url.h"

#define JV_STREAM_MAX_W   800   /**< widest picture asked of the server on the RW20 (libavcodec mpeg1video decodes 800x450 in 7-10 ms per frame on the RW20 [measured]); the Pi asks more, see jv_stream_limits() */
#define JV_STREAM_MIN_W    64
#define JV_STREAM_H       480   /**< maxHeight; the width limit decides for 16:9 */
#define JV_STREAM_VBITRATE 2500000   /**< the RW20 rate measured with the 800x450 decode [measured] */
#define JV_STREAM_PI_MAX_W 1280   /**< Raspberry Pi 4/400: pl_mpeg decodes 1280x720 at ~120 fps (measured), 74 with the YUV->RGB step */
#define JV_STREAM_PI_H     720
#define JV_STREAM_PI_VBITRATE 4000000
#define JV_STREAM_PI3_MAX_W 800   /**< Raspberry Pi 3: pl_mpeg 800x480 at ~107 fps, 59 with the YUV->RGB step; 1280x720 only 26 (measured) */
#define JV_STREAM_PI3_H     480
#define JV_STREAM_PI3_VBITRATE 2000000

/** Which decoder budget applies: the RW20, a Pi 4/400, a Pi 3. */
enum { JV_TIER_RW20 = 0, JV_TIER_PI4 = 1, JV_TIER_PI3 = 2 };

/** The three limits of the stream request.  Runtime values because the board decides: the RW20 asks 800x480 at 2.5 Mbit/s. */
typedef struct { int max_w, max_h, vbitrate; } JvStreamLimits;
/** The limits for the decoder tier (JV_TIER_*; any other value = RW20).  Pure. */
JvStreamLimits jv_stream_limits(int tier);

/* The hardware tier: the board's H.264 decoder takes H.264 in TS, stereo 48 kHz MP2 audio, up to 1920x1080 at 8 Mbit. */
#define JV_STREAM_HW_MAX_W 1920
#define JV_STREAM_HW_H     1080
#define JV_STREAM_HW_VBITRATE 8000000

/** The hardware tier's limits: the surface size clamped to 1920x1080, the bitrate fixed at 8 Mbit.  Pure. */
JvStreamLimits jv_stream_limits_hw(int surface_w, int surface_h);

/** Which decoder plays: the V4L2 memory-to-memory H.264 decoder when the probe found one, libavcodec (MPEG-1/MP2) anywhere else. */
typedef enum { JV_DEC_LAVC = 0, JV_DEC_HW = 1 } JvDecoder;
/** The decoder for what the probe found (vid_v4l2_available(): 1 = a usable M2M decoder).  Pure; the board is not an input. */
JvDecoder jv_decoder_choose(int m2m_h264_present);
/** The stream request for the chosen decoder and the screen (its own size, w x h > 0): the screen clamped to the decoder's ceiling
 *  (hardware 1920x1080 at 8 Mbit; libavcodec 800x480 at 2.5 Mbit, the slowest-core budget measured on the RW20), the bitrate scaled down for a smaller picture.  Pure. */
JvStreamLimits jv_stream_request(JvDecoder dec, int screen_w, int screen_h);

/** Lists.  `lib` is a library id or ""/NULL for all libraries; page = start/limit. */
int jv_path_resume(char *out, size_t cap, const char *uid, int limit);
int jv_path_next_up(char *out, size_t cap, const char *uid, int limit);
int jv_path_movies(char *out, size_t cap, const char *uid, const char *lib, int start, int limit);
int jv_path_shows(char *out, size_t cap, const char *uid, const char *lib, int start, int limit);
int jv_path_seasons(char *out, size_t cap, const char *uid, const char *series_id);
int jv_path_episodes(char *out, size_t cap, const char *uid, const char *series_id, const char *season_id);
int jv_path_similar(char *out, size_t cap, const char *uid, const char *id, int limit);
/** Search is three requests: items, people, genres. */
int jv_path_search_items(char *out, size_t cap, const char *uid, const char *term, int limit);
int jv_path_search_people(char *out, size_t cap, const char *term, int limit);
int jv_path_search_genres(char *out, size_t cap, const char *term, int limit);
int jv_path_by_person(char *out, size_t cap, const char *uid, const char *person_id, int start, int limit);
int jv_path_by_genre(char *out, size_t cap, const char *uid, const char *genre_id, int start, int limit);
/** One item with People, Overview, Genres and MediaSources (the streams). */
int jv_path_detail(char *out, size_t cap, const char *uid, const char *id);

/**
 * The MPEG-1 + MP2 program stream.  `channels` 1 or 2 (anything else is 1), `rate` the mix bus rate in Hz
 * (8000..48000), `max_w` JV_STREAM_MIN_W..JV_STREAM_PI_MAX_W, `max_h` 1..JV_STREAM_PI_H, `vbitrate` 1..JV_STREAM_PI_VBITRATE (take them from jv_stream_limits()), `audio_index` the server's stream index (<0 leaves it out
 * and the server picks), `start_ms` >= 0 (0 leaves StartTimeTicks out), `session_id` 32 hex from jf_session_id()
 * and fresh for every request, `device_id` non-empty.
 */
int jv_path_stream(char *out, size_t cap, const char *id, const char *media_source_id, int channels, int rate,
                   int max_w, int max_h, int vbitrate, int audio_index, long start_ms, const char *session_id, const char *device_id);
/**
 * The hardware tier's stream: H.264 in TS with stereo MP2 at `rate` (the sink's granted rate, 8000..48000: the mixer does not resample, so a stream at any other rate plays slow); there is no channel argument.
 * `max_w` 64..JV_STREAM_HW_MAX_W, `max_h` 1..JV_STREAM_HW_H, `vbitrate` 1..JV_STREAM_HW_VBITRATE (take them from
 * jv_stream_limits_hw()); the other arguments mean what they mean for jv_path_stream().
 */
int jv_path_stream_hw(char *out, size_t cap, const char *id, const char *media_source_id, int rate,
                      int max_w, int max_h, int vbitrate, int audio_index, long start_ms, const char *session_id, const char *device_id);
/** The subtitle track as SRT (the server converts every text codec); `index` is the stream index, >= 0. */
int jv_path_subtitle(char *out, size_t cap, const char *id, const char *media_source_id, int index);
/** DELETE target that ends a transcode job; both values are checked (device id percent-encoded). */
int jv_path_end_job(char *out, size_t cap, const char *device_id, const char *session_id);

/** POST targets of the three playback reports. */
int jv_path_playing(char *out, size_t cap);
int jv_path_progress(char *out, size_t cap);
int jv_path_stopped(char *out, size_t cap);

typedef struct {
    const char *item_id;          /**< 32 hex */
    const char *media_source_id;  /**< 32 hex */
    const char *session_id;       /**< 32 hex */
    long position_ms;             /**< >= 0 */
    int audio_index;              /**< <0 sends 0 */
    int sub_index;                /**< <0 = off, sent as -1 */
    int paused;
    const char *event;            /**< progress only: NULL, "timeupdate", "pause", "unpause" or "seek" */
} JvReport;

/** JSON bodies.  Started and progress carry every field; stopped only item, source, session and position. */
int jv_body_started(char *out, size_t cap, const JvReport *r);
int jv_body_progress(char *out, size_t cap, const JvReport *r);
int jv_body_stopped(char *out, size_t cap, const JvReport *r);

#endif /* ARCA_JV_URL_H */
