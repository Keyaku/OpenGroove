/* audio_export.h — writes the disc's audio out as WAV files.
 *
 * The five DANCEXA files each interleave eight XA channels. A channel is not
 * always one song: some carry several tracks back to back, separated by digital
 * silence (the zeroed padding sectors), so the exporter decodes every channel
 * whole and splits it at long silences. The tracks that are the song table's
 * (xa.h: `bust_xa_songs`) are named for their song; the rest are extras.
 *
 * Writes asset content: point it at a directory under the git-ignored
 * `proprietary/`, never into the repository.
 */
#ifndef BUST_APP_AUDIO_EXPORT_H
#define BUST_APP_AUDIO_EXPORT_H

#include "../util/bust_a_groove.h"

/* A stereo 16-bit WAV. */
bool bust_wav_write(char const *path, s16 const *pcm, u32 frames, u32 rate);

/* Calls `cb` for every track found in the XA files: the song-table songs first
 * in table order are named `songNN`, the rest `extra_xa<file>_ch<channel>_t<track>`;
 * `pcm` is stereo 16-bit at `rate` and is valid only during the call. Returns the
 * number of tracks, or -1 when the XA files cannot be read. */
typedef void (*bust_xa_track_fn)(void *user, char const *name, s16 const *pcm, u32 frames, u32 rate);
int bust_audio_for_each_xa_track(char const *disc, bust_xa_track_fn cb, void *user);

/* Decodes every channel of `<disc>/XA/DANCEXA1..5.XA` (RAW sectors) and writes
 * the tracks to `<outdir>/music/` with a `manifest.txt`. Returns the number of
 * tracks written, or -1 when the XA files cannot be read. */
int bust_audio_export_xa(char const *disc, char const *outdir);

#endif
