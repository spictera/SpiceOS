// Persistent CPU-only whisper.cpp worker for the QEMU voice bridge.
#include "whisper.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    auto options = whisper_context_default_params();
    options.use_gpu = false;
    auto *model = whisper_init_from_file_with_params(argv[1],options);
    if (!model) return 1;

    auto params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    params.n_threads = 2;
    params.language = "en";
    params.no_context = params.no_timestamps = params.single_segment = true;
    params.print_progress = params.print_realtime = params.print_timestamps = false;
    params.max_tokens = 24;

    puts("READY");
    fflush(stdout);
    uint32_t count;
    while (fread(&count,sizeof(count),1,stdin) == 1)
    {
        if (!count || count > 64000) break;
        std::vector<int16_t> pcm(count);
        if (fread(pcm.data(),sizeof(pcm[0]),count,stdin) != count) break;
        std::vector<float> samples(count < 19200 ? 19200 : count,0);
        for (unsigned i = 0; i < count; ++i) samples[i] = pcm[i] / 32768.0f;
        // Whisper encodes one context position per 20 ms. Leave room for
        // trailing silence while avoiding a full 30-second encode.
        params.audio_ctx = std::max<size_t>(160, (samples.size() + 319) / 320 + 16);
        if (!whisper_full(model,params,samples.data(),samples.size()) &&
            whisper_full_n_segments(model))
        {
            for (const char *text = whisper_full_get_segment_text(model,0); *text; ++text)
                putchar(*text == '\r' || *text == '\n' ? ' ' : *text);
        }
        putchar('\n');
        fflush(stdout);
    }
    whisper_free(model);
    return 0;
}
