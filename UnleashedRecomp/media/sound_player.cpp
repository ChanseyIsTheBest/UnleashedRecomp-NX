#include "sound_player.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <thread>
#include <vector>

#include <fmt/format.h>
#include <opus/opus.h>

#include "common.h"
#include "sound_file.h"

namespace media::sound
{
    namespace
    {
        constexpr int kOpusRate = 48000;
        constexpr int kPacket = 960; // 20 ms
        constexpr int kPreroll = 10; // packets decoded before the one a jump lands in (Opus has mostly settled after 4)

        constexpr uint32_t kRingBlocks = 1024; // 0.68 s at 48 kHz
        constexpr uint32_t kFull = 720;        // how far ahead of the mixer
        constexpr uint32_t kLow = 480;         // where it is filled up again
        constexpr uint32_t kNear = 64;         // voices this close together share a reader
        constexpr double kHeadSeconds = 0.16;
        constexpr size_t kChunkBytes = 48 * 1024; // of packets in one read: 3 s of stereo music
        constexpr size_t kHeadBytes = 6u << 20;   // of heads in all, before the ones not used for longest go
        constexpr size_t kMostReaders = 32;
        constexpr int64_t kIdleNs = 10'000'000'000;
        constexpr int64_t kSharedNs = 1'000'000'000;
        constexpr int64_t kMostWaitNs = 250'000'000;
        constexpr double kMovieGiveUpMs = 2000;

        Settings g_settings;

        // ---- from Opus' 48 kHz to the sound's own rate ---------------------------------------------------------------------------------------

        // Sonic Adventure 2's port's filter (its rex/filesystem adx_opus.cpp, GPL-3.0; the converter uses the same): a windowed sinc centred on each
        // output sample, so that there is no delay.
        struct Taps
        {
            int num = 1, den = 1, taps = 1, first = 0;
            std::vector<float> rows;
        };

        double Bessel0(double x)
        {
            double sum = 1, term = 1;
            for (int k = 1; k < 30; ++k)
            {
                term *= (x / (2 * k)) * (x / (2 * k));
                sum += term;
            }
            return sum;
        }

        Taps MakeTaps(int from, int to)
        {
            constexpr double kPi = 3.14159265358979323846, kHalf = 16, kBeta = 8.0, kPass = 0.97;
            Taps t;
            const int g = std::gcd(from, to);
            t.num = from / g;
            t.den = to / g;
            const double scale = std::min(1.0, double(to) / double(from));
            const double fc = kPass * scale;
            const int half = int(std::ceil(kHalf / scale));
            t.taps = 2 * half;
            t.first = half - 1;
            t.rows.resize(size_t(t.den) * size_t(t.taps));
            for (int p = 0; p < t.den; ++p)
            {
                float* const row = t.rows.data() + size_t(p) * size_t(t.taps);
                double sum = 0;
                for (int j = 0; j < t.taps; ++j)
                {
                    const double d = double(j - t.first) - double(p) / double(t.den);
                    const double x = d / double(half + 1);
                    const double w = std::abs(x) >= 1 ? 0 : Bessel0(kBeta * std::sqrt(1 - x * x)) / Bessel0(kBeta);
                    const double s = d == 0 ? 1 : std::sin(kPi * fc * d) / (kPi * fc * d);
                    row[j] = float(fc * s * w);
                    sum += fc * s * w;
                }
                for (int j = 0; j < t.taps; ++j)
                    row[j] /= float(sum);
            }
            return t;
        }

        const Taps& TapsFor(uint32_t rate)
        {
            static const Taps to32 = MakeTaps(kOpusRate, 32000);
            static const Taps same;
            return rate == 32000 ? to32 : same;
        }

        // ---- a sound's packets in order into samples at its own rate -------------------------------------------------------------------------

        // Everything here is one thread's at a time.
        class Renderer
        {
        public:
            ~Renderer()
            {
                for (OpusDecoder* decoder : decoders_)
                {
                    if (decoder)
                        opus_decoder_destroy(decoder);
                }
            }

            // From `sample` on; `exact`: as if it had been decoded from its start.
            void Start(const SoundFile::Sound& s, int64_t sample, bool exact)
            {
                sound_ = &s;
                taps_ = &TapsFor(s.rate);
                next_ = sample;
                const int64_t lowest = sample * taps_->num / taps_->den - taps_->first;
                packet = exact ? 0 : uint32_t(std::max<int64_t>(0, (std::max<int64_t>(lowest, 0) + s.skip) / kPacket - kPreroll));
                windowAt_ = int64_t(packet) * kPacket - s.skip;
                window_[0].clear();
                window_[1].clear();
                fresh_ = true;
            }

            uint32_t packet = 0; // the next one wanted

            // One packet: false when it is damaged; nullptr (a movie's damaged one): 20 ms that fade from what was before.
            // put(channel, sample, samples, count) for every sample that is ready with it.
            template<typename Put>
            bool Step(const uint8_t* bytes, uint32_t length, const Put& put)
            {
                const uint32_t channels = sound_->channels;
                OpusDecoder*& decoder = decoders_[channels - 1];
                const bool first = fresh_;
                if (!decoder)
                {
                    int error = 0;
                    decoder = opus_decoder_create(kOpusRate, int(channels), &error);
                }
                else if (fresh_)
                {
                    opus_decoder_ctl(decoder, OPUS_RESET_STATE);
                }
                fresh_ = false;
                float pcm[kPacket * 2];
                int got = decoder && (length || (!bytes && !first)) ? opus_decode_float(decoder, bytes, int(length), pcm, kPacket, 0) : -1;
                if (!bytes && got != kPacket)
                {
                    std::fill(std::begin(pcm), std::end(pcm), 0.0f);
                    got = kPacket;
                }
                ++packet;
                if (got != kPacket)
                    return false;
                const size_t had = window_[0].size();
                for (uint32_t c = 0; c < channels; ++c)
                {
                    window_[c].resize(had + kPacket);
                    float* const to = window_[c].data() + had;
                    for (int i = 0; i < kPacket; ++i)
                        to[i] = pcm[size_t(i) * channels + c];
                }

                // The samples that all their taps are there for.
                const int64_t end = windowAt_ + int64_t(window_[0].size());
                const Taps& t = *taps_;
                const int64_t most = int64_t(sound_->blocks) * kAdxBlockSamples;
                int64_t last;
                if (t.den == 1 && t.num == 1)
                    last = std::min(end, most);
                else
                    last = std::min((end - t.taps + t.first) * t.den / t.num, most);
                if (last > next_)
                {
                    const uint32_t count = uint32_t(last - next_);
                    out_.resize(count);
                    for (uint32_t c = 0; c < channels; ++c)
                    {
                        if (t.taps == 1)
                        {
                            put(c, next_, window_[c].data() + (next_ - windowAt_), count);
                            continue;
                        }
                        for (uint32_t i = 0; i < count; ++i)
                        {
                            const int64_t q = (next_ + i) * t.num;
                            const int64_t from = q / t.den - t.first;
                            const float* const row = t.rows.data() + size_t(q % t.den) * size_t(t.taps);
                            float sum = 0;
                            // (before the first packet: silence)
                            for (int j = int(std::max<int64_t>(0, windowAt_ - from)); j < t.taps; ++j)
                                sum += window_[c][size_t(from + j - windowAt_)] * row[j];
                            out_[i] = sum;
                        }
                        put(c, next_, out_.data(), count);
                    }
                    next_ = last;
                }
                // What later samples do not need.
                const int64_t keep = std::min(end, std::max(windowAt_, next_ * t.num / t.den - t.first));
                if (keep > windowAt_)
                {
                    for (uint32_t c = 0; c < channels; ++c)
                        window_[c].erase(window_[c].begin(), window_[c].begin() + ptrdiff_t(keep - windowAt_));
                    windowAt_ = keep;
                }
                return true;
            }

            int64_t Next() const { return next_; }

        private:
            const SoundFile::Sound* sound_ = nullptr;
            const Taps* taps_ = nullptr;
            OpusDecoder* decoders_[2] = {}; // made by the first packet
            bool fresh_ = true;
            std::vector<float> window_[2], out_;
            int64_t windowAt_ = 0; // the 48 kHz sample (0: the sound's first) window_ starts at
            int64_t next_ = 0;     // the sample at the sound's rate that is made next
        };

        // ---- what is known of a sound in use -------------------------------------------------------------------------------------------------

        struct Sound
        {
            uint32_t id = 0;
            std::shared_ptr<SoundFile> file;
            const SoundFile::Sound* s = nullptr;
            int64_t used = 0;

            // The packets' table, on the decoder's thread.
            bool loaded = false;
            std::vector<uint32_t> at; // from the first packet on, and the end
            std::vector<uint16_t> crc;

            bool broken = false; // under the lock from here on
            bool headWanted = false, headBusy = false;
            uint32_t headBlocks = 0; // ready
            std::vector<int16_t> head; // a channel after the other

            // A movie's: since when a piece has not been there, for the layers with the fold and for the one with what is beyond full scale.
            struct Late
            {
                int64_t since = 0, last = 0;
            } late[2];
        };

        struct Reader
        {
            Sound* sound = nullptr;
            bool busy = false, filling = false;
            uint32_t first = 0, end = 0; // the blocks in the ring
            uint32_t want = 0;           // the next one the mixer asks for
            int64_t used = 0;
            uint32_t waiting = 0;

            // The decoder's thread's.
            Renderer renderer;
            std::vector<float> ring[2];
            struct Chunk
            {
                uint32_t first = 0, last = 0;
                Buffer bytes;
            } chunks[2];
        };

        Mutex g_mutex;
        Signal g_work, g_ready;
        std::map<uint32_t, std::unique_ptr<Sound>> g_sounds;
        std::vector<std::unique_ptr<Reader>> g_readers;
        Counts g_counts;
        size_t g_headBytes = 0;
        bool g_started = false;
        double g_reported = 0;

        double Ms(int64_t ns) { return double(ns) / 1e6; }

        void Broken(Sound& sound, const char* why)
        {
            // (under the lock)
            if (!sound.broken)
            {
                LogLine(fmt::format("[sound] {}: sound {}: {}: the game's own is used from here on, if it is there", sound.file->name,
                    sound.id - sound.file->firstId, why));
            }
            sound.broken = true;
            ++g_counts.damaged;
        }

        void ThreadMain();

        // Under the lock.
        Sound* Of(uint32_t id)
        {
            const auto it = g_sounds.find(id);
            if (it != g_sounds.end())
            {
                it->second->used = NowNs();
                return it->second.get();
            }
            uint32_t index = 0;
            auto file = FindSound(id, &index);
            if (!file)
                return nullptr;
            auto sound = std::make_unique<Sound>();
            sound->id = id;
            sound->s = &file->sounds[index];
            sound->file = std::move(file);
            sound->used = NowNs();
            return g_sounds.emplace(id, std::move(sound)).first->second.get();
        }

        uint32_t HeadBlocks(const SoundFile::Sound& s)
        {
            return std::min(s.blocks, uint32_t(kHeadSeconds * s.rate / kAdxBlockSamples));
        }

        void WantHead(Sound& sound)
        {
            if (sound.headBlocks == 0 && !sound.headWanted && !sound.broken)
            {
                sound.headWanted = true;
                g_work.Wake();
            }
        }

        // A reader that comes to `block` next.
        Reader* StartReader(Sound& sound, uint32_t block)
        {
            const int64_t now = NowNs();
            Reader* reader = nullptr;
            for (auto& r : g_readers)
            {
                if (r->busy || r->waiting)
                    continue;
                // At its sound's end, or not asked for a while.
                const bool over = !r->sound || r->want >= r->sound->s->blocks || now - r->used > kSharedNs;
                if (over && (!reader || r->used < reader->used))
                    reader = r.get();
            }
            if (!reader && g_readers.size() < kMostReaders)
                reader = g_readers.emplace_back(std::make_unique<Reader>()).get();
            if (!reader)
            {
                for (auto& r : g_readers)
                {
                    if (!r->busy && !r->waiting && (!reader || r->used < reader->used))
                        reader = r.get();
                }
                if (!reader)
                    return nullptr;
            }
            const bool same = reader->sound == &sound;
            reader->sound = &sound;
            reader->first = reader->end = reader->want = block;
            reader->used = now;
            reader->filling = true;
            if (!same)
            {
                for (Reader::Chunk& chunk : reader->chunks)
                    chunk.first = chunk.last = 0;
            }
            // Next to the start as if it had been played from there: what comes after the head goes on where the head ends.
            reader->renderer.Start(*sound.s, int64_t(block) * kAdxBlockSamples, block <= HeadBlocks(*sound.s));
            g_work.Wake();
            return reader;
        }

        // ---- the decoder's thread ---------------------------------------------------------------------------------------------------------------

        bool LoadTable(Sound& sound)
        {
            if (sound.loaded)
                return true;
            const SoundFile::Sound& s = *sound.s;
            std::vector<uint8_t> table(size_t(s.packets) * 4);
            if (!sound.file->Read(s.tableAt, table.data(), table.size()) || Crc32(table.data(), table.size()) != s.tableCrc)
                return false;
            sound.at.resize(size_t(s.packets) + 1);
            sound.crc.resize(s.packets);
            uint64_t at = 0;
            for (uint32_t i = 0; i < s.packets; ++i)
            {
                sound.at[i] = uint32_t(at);
                at += Le16(table.data() + size_t(i) * 4);
                sound.crc[i] = uint16_t(Le16(table.data() + size_t(i) * 4 + 2));
            }
            sound.at[s.packets] = uint32_t(at);
            sound.loaded = at == s.length;
            return sound.loaded;
        }

        bool ReadPackets(const Sound& sound, uint32_t first, uint32_t last, Buffer& to)
        {
            const uint32_t bytes = sound.at[last] - sound.at[first];
            const uint64_t packets = sound.s->tableAt + uint64_t(sound.s->packets) * 4;
            return sound.file->Read(packets + sound.at[first], to.Need(std::max(bytes, 1u)), bytes);
        }

        const uint8_t* Packet(const Sound& sound, const uint8_t* chunk, uint32_t first, uint32_t packet, uint32_t* length)
        {
            const uint8_t* const p = chunk + (sound.at[packet] - sound.at[first]);
            *length = sound.at[packet + 1] - sound.at[packet];
            return uint16_t(Crc32(p, *length)) == sound.crc[packet] ? p : nullptr;
        }

        // A packet of a movie's sound that is damaged. (Not under the lock.)
        void Lost(Sound& sound, uint32_t packet)
        {
            if (!sound.file->damaged.exchange(true))
            {
                LogLine(fmt::format("[sound] {}: sound {}: its Opus is damaged at {:.1f} s: silence there", sound.file->name, sound.id - sound.file->firstId,
                    packet * 0.02));
            }
            std::lock_guard lock(g_mutex);
            ++g_counts.damaged;
        }

        uint32_t ChunkEnd(const Sound& sound, uint32_t first)
        {
            uint32_t last = first + 1;
            while (last < sound.s->packets && sound.at[last + 1] - sound.at[first] <= kChunkBytes)
                ++last;
            return last;
        }

        void DecodeHead(Lock& lock, Sound& sound)
        {
            static Renderer renderer;
            static Buffer bytes;
            const SoundFile::Sound& s = *sound.s;
            const uint32_t blocks = HeadBlocks(s), samples = blocks * kAdxBlockSamples;
            sound.headBusy = true;
            lock.unlock();
            const int64_t start = NowNs();
            std::vector<int16_t> head(size_t(samples) * s.channels);
            const char* why = nullptr;
            uint32_t packets = 0;
            if (!LoadTable(sound))
                why = "the table of its Opus packets is damaged";
            else
            {
                const uint32_t last = std::min<uint32_t>(s.packets, uint32_t((s.skip + uint64_t(samples) * kOpusRate / s.rate + 64 + kPacket - 1) / kPacket));
                renderer.Start(s, 0, true);
                if (!ReadPackets(sound, 0, last, bytes))
                {
                    if (sound.file->movie)
                        memset(bytes.data(), 0, sound.at[last]); // (each packet is seen to be damaged)
                    else
                        why = "its Opus could not be read";
                }
                while (!why && renderer.packet < last && renderer.Next() < samples)
                {
                    uint32_t length;
                    const uint8_t* p = Packet(sound, bytes.data(), 0, renderer.packet, &length);
                    ++packets;
                    const bool lost = !p && sound.file->movie;
                    if (lost)
                    {
                        Lost(sound, renderer.packet);
                        length = 0;
                    }
                    if ((!p && !lost) || !renderer.Step(p, length, [&](uint32_t channel, int64_t sample, const float* from, uint32_t count)
                        {
                            for (uint32_t i = 0; i < count && sample + i < samples; ++i)
                                head[size_t(channel) * samples + size_t(sample + i)] = int16_t(std::lrintf(std::clamp(from[i] * 32768.0f, -32768.0f, 32767.0f)));
                        }))
                        why = "a packet of its Opus is damaged";
                }
            }
            const int64_t end = NowNs();
            lock.lock();
            sound.headBusy = false;
            sound.headWanted = false;
            g_counts.decodeMs += Ms(end - start);
            g_counts.packets += packets;
            ++g_counts.heads;
            if (why)
            {
                Broken(sound, why);
            }
            else
            {
                sound.head = std::move(head);
                sound.headBlocks = blocks;
                g_headBytes += sound.head.size() * 2;
            }
            g_ready.WakeAll();
        }

        // One packet more for a reader.
        void Fill(Lock& lock, Reader& r)
        {
            Sound& sound = *r.sound;
            const SoundFile::Sound& s = *sound.s;
            r.busy = true;
            for (uint32_t c = 0; c < s.channels; ++c)
                r.ring[c].resize(size_t(kRingBlocks) * kAdxBlockSamples);
            // The places of the oldest blocks are the ones it writes to.
            const uint32_t reach = uint32_t(r.renderer.Next() / kAdxBlockSamples) + uint32_t(kPacket / kAdxBlockSamples) + 4;
            if (reach > kRingBlocks)
                r.first = std::max(r.first, reach - kRingBlocks);
            lock.unlock();

            const int64_t start = NowNs();
            int64_t readNs = 0;
            const char* why = nullptr;
            bool decoded = false;
            if (!LoadTable(sound))
                why = "the table of its Opus packets is damaged";
            else if (r.renderer.packet < s.packets)
            {
                const uint32_t packet = r.renderer.packet;
                if (packet < r.chunks[0].first || packet >= r.chunks[0].last)
                {
                    std::swap(r.chunks[0], r.chunks[1]); // (read ahead, below)
                    if (packet < r.chunks[0].first || packet >= r.chunks[0].last)
                    {
                        const int64_t from = NowNs();
                        r.chunks[0].first = packet;
                        r.chunks[0].last = ChunkEnd(sound, packet);
                        if (!ReadPackets(sound, packet, r.chunks[0].last, r.chunks[0].bytes))
                        {
                            if (sound.file->movie)
                            {
                                memset(r.chunks[0].bytes.data(), 0, sound.at[r.chunks[0].last] - sound.at[packet]);
                            }
                            else
                            {
                                r.chunks[0].last = r.chunks[0].first;
                                why = "its Opus could not be read";
                            }
                        }
                        readNs = NowNs() - from;
                    }
                }
                if (!why)
                {
                    uint32_t length;
                    const uint8_t* p = Packet(sound, r.chunks[0].bytes.data(), r.chunks[0].first, packet, &length);
                    decoded = true;
                    const bool lost = !p && sound.file->movie;
                    if (lost)
                    {
                        Lost(sound, packet);
                        length = 0;
                    }
                    if ((!p && !lost) || !r.renderer.Step(p, length, [&](uint32_t channel, int64_t sample, const float* from, uint32_t count)
                        {
                            float* const ring = r.ring[channel].data();
                            for (uint32_t i = 0; i < count; ++i)
                                ring[size_t(sample + i) % (size_t(kRingBlocks) * kAdxBlockSamples)] = from[i];
                        }))
                        why = "a packet of its Opus is damaged";
                }
            }
            else
            {
                why = "its Opus ends too early";
            }
            const int64_t end = NowNs();

            lock.lock();
            r.busy = false;
            r.end = std::max(r.end, uint32_t(r.renderer.Next() / kAdxBlockSamples));
            if (r.end >= s.blocks || r.end >= r.want + kFull)
                r.filling = false;
            g_counts.packets += decoded;
            g_counts.decodeMs += Ms(end - start - readNs);
            g_counts.soundSeconds += decoded ? double(kPacket) / kOpusRate : 0;
            if (readNs)
            {
                g_counts.readMs += Ms(readNs);
                ++g_counts.reads;
            }
            if (why)
            {
                Broken(sound, why);
                r.filling = false;
            }
            if (r.waiting)
                g_ready.WakeAll();
        }

        // The packets after the ones at hand, well before they are needed.
        bool ReadAhead(Lock& lock, Reader& r)
        {
            if (!r.sound || r.sound->broken || !r.sound->loaded)
                return false;
            const uint32_t next = r.chunks[0].last;
            if (r.chunks[0].first == next || r.renderer.packet < r.chunks[0].first || r.renderer.packet >= next || next >= r.sound->s->packets ||
                next - r.renderer.packet > 75 || (r.chunks[1].first == next && r.chunks[1].last > next))
                return false;
            const Sound& sound = *r.sound;
            r.busy = true;
            lock.unlock();
            const int64_t start = NowNs();
            r.chunks[1].first = next;
            r.chunks[1].last = ChunkEnd(sound, next);
            if (!ReadPackets(sound, next, r.chunks[1].last, r.chunks[1].bytes))
                r.chunks[1].last = next; // (once more when it is needed)
            const int64_t end = NowNs();
            lock.lock();
            r.busy = false;
            g_counts.readMs += Ms(end - start);
            ++g_counts.reads;
            return r.chunks[1].last != next;
        }

        void Report(const Counts& c)
        {
            LogLine(fmt::format("[sound] {:.0f} s of Opus decoded, {:.2f} ms for a second of it ({} packets, {} sounds' starts); {} sounds started, {} jumps; the "
                "mixer waited {} times, {:.1f} ms in all ({:.1f} the longest), {} blocks came too late; {} reads of {:.1f} ms; {} damaged",
                c.soundSeconds, c.decodeMs / std::max(c.soundSeconds, 0.02), c.packets, c.heads, c.starts, c.jumps, c.waits, c.waitMs, c.waitMost, c.late,
                c.reads, c.readMs / double(std::max<uint64_t>(c.reads, 1)), c.damaged));
        }

        // Nothing to decode: what has not been used for a while goes. Whether there is anything left to look after.
        bool CleanUp()
        {
            const int64_t now = NowNs();
            bool active = false;
            for (auto& r : g_readers)
            {
                if (!r->sound || r->busy || r->waiting)
                    continue;
                if (now - r->used < kIdleNs)
                {
                    active = true;
                    continue;
                }
                r->sound = nullptr;
                for (Reader::Chunk& chunk : r->chunks)
                {
                    chunk.first = chunk.last = 0;
                    chunk.bytes.Release();
                }
            }
            for (auto it = g_sounds.begin(); it != g_sounds.end();)
            {
                Sound& sound = *it->second;
                bool read = sound.headWanted || sound.headBusy;
                for (auto& r : g_readers)
                    read = read || r->sound == &sound;
                if (read || now - sound.used < kIdleNs)
                {
                    active = active || !read;
                    ++it;
                    continue;
                }
                if (sound.loaded)
                {
                    sound.loaded = false;
                    std::vector<uint32_t>().swap(sound.at);
                    std::vector<uint16_t>().swap(sound.crc);
                    sound.file->Close(); // (another sound of the file opens it again)
                }
                ++it;
            }
            while (g_headBytes > kHeadBytes)
            {
                Sound* oldest = nullptr;
                for (auto& [id, sound] : g_sounds)
                {
                    if (sound->headBlocks && (!oldest || sound->used < oldest->used))
                        oldest = sound.get();
                }
                if (!oldest)
                    break;
                g_headBytes -= oldest->head.size() * 2;
                oldest->headBlocks = 0;
                std::vector<int16_t>().swap(oldest->head);
            }
            return active;
        }

        void ThreadMain()
        {
            Lock lock(g_mutex);
            for (;;)
            {
                // Who is closest to running dry; the sounds' starts when nobody is close.
                Reader* reader = nullptr;
                int64_t least = INT64_MAX;
                for (auto& r : g_readers)
                {
                    if (!r->sound || r->sound->broken || !r->filling)
                        continue;
                    const int64_t left = int64_t(r->end) - int64_t(r->want) - (r->waiting ? 1 << 20 : 0);
                    if (left < least)
                    {
                        least = left;
                        reader = r.get();
                    }
                }
                if (!reader || least > 60)
                {
                    Sound* head = nullptr;
                    for (auto& [id, sound] : g_sounds)
                    {
                        if (sound->headWanted && !sound->broken && (!head || sound->used < head->used))
                            head = sound.get();
                    }
                    if (head)
                    {
                        DecodeHead(lock, *head);
                        continue;
                    }
                }
                if (reader)
                {
                    Fill(lock, *reader);
                    continue;
                }
                bool read = false;
                for (size_t i = 0; i < g_readers.size() && !read; ++i)
                    read = ReadAhead(lock, *g_readers[i]);
                if (read)
                    continue;
                if (g_settings.log && g_counts.soundSeconds > g_reported + 30)
                {
                    g_reported = g_counts.soundSeconds;
                    const Counts counts = g_counts;
                    lock.unlock();
                    Report(counts);
                    lock.lock();
                    continue;
                }
                if (CleanUp())
                    g_work.WaitFor(lock, 2'000'000'000);
                else
                    g_work.Wait(lock);
            }
        }

        void Coming(uint32_t id)
        {
            std::lock_guard lock(g_mutex);
            if (Sound* const sound = Of(id))
                WantHead(*sound);
        }

        inline void PutSample(uint8_t* to, float value)
        {
            const uint32_t bits = __builtin_bswap32(std::bit_cast<uint32_t>(std::clamp(value, -1.0f, 32767.0f / 32768.0f)));
            memcpy(to, &bits, 4);
        }
    }

    void SetUp(const Settings& settings)
    {
        g_settings = settings;
        g_soundComing = Coming;
        if (!g_started)
        {
            g_started = StartThread("sound decode", ThreadMain, 0x40000, settings.priority);
            if (!g_started)
                LogLine("[sound] the thread for the Opus sounds could not be started");
        }
    }

    uint32_t Take(uint32_t id, uint32_t block, uint32_t blocks, uint8_t* const* out)
    {
        Lock lock(g_mutex);
        Sound* const sound = Of(id);
        if (!sound || block >= sound->s->blocks)
            return 0;
        const SoundFile::Sound& s = *sound->s;
        blocks = std::min(blocks, s.blocks - block);
        g_counts.blocks += blocks;
        if (block == 0)
            ++g_counts.starts;

        uint32_t done = 0;
        int64_t waitStart = 0;
        const auto stopWaiting = [&]
            {
                if (waitStart)
                {
                    const double ms = Ms(NowNs() - waitStart);
                    ++g_counts.waits;
                    g_counts.waitMs += ms;
                    g_counts.waitMost = std::max(g_counts.waitMost, ms);
                }
            };
        while (done < blocks && !sound->broken)
        {
            const uint32_t at = block + done;
            const uint32_t headBlocks = HeadBlocks(s);
            if (at < sound->headBlocks)
            {
                const uint32_t n = std::min(blocks - done, sound->headBlocks - at);
                const uint32_t samples = sound->headBlocks * kAdxBlockSamples;
                for (uint32_t c = 0; c < s.channels; ++c)
                {
                    const int16_t* const from = sound->head.data() + size_t(c) * samples + size_t(at) * kAdxBlockSamples;
                    for (uint32_t i = 0; i < n * kAdxBlockSamples; ++i)
                        PutSample(out[c] + (size_t(done) * kAdxBlockSamples + i) * 4, float(from[i]) / 32768.0f);
                }
                done += n;
                // What comes after it, while it plays.
                if (sound->headBlocks < s.blocks)
                {
                    bool there = false;
                    for (auto& r : g_readers)
                    {
                        if (r->sound == sound && headBlocks >= r->first && headBlocks <= r->end && r->want <= headBlocks + kNear)
                        {
                            r->used = NowNs();
                            there = true;
                        }
                    }
                    if (!there)
                        StartReader(*sound, headBlocks);
                }
                continue;
            }

            // The reader that is at this place, or on its way: the closest one, so that voices that play the same sound a little apart keep
            // their own.
            Reader* reader = nullptr;
            const auto apart = [&](const Reader& r) { return std::abs(int64_t(r.want) - int64_t(at)); };
            for (auto& r : g_readers)
            {
                if (r->sound == sound && at >= r->first && at <= r->end + kNear && (!reader || apart(*r) < apart(*reader)))
                    reader = r.get();
            }
            if (reader && at < reader->end)
            {
                const uint32_t n = std::min(blocks - done, reader->end - at);
                for (uint32_t c = 0; c < s.channels; ++c)
                {
                    const float* const ring = reader->ring[c].data();
                    for (uint32_t b = 0; b < n; ++b)
                    {
                        const float* const from = ring + size_t((at + b) % kRingBlocks) * kAdxBlockSamples;
                        uint8_t* const to = out[c] + size_t(done + b) * kAdxBlockSamples * 4;
                        for (uint32_t i = 0; i < kAdxBlockSamples; ++i)
                            PutSample(to + i * 4, from[i]);
                    }
                }
                done += n;
                reader->want = std::max(reader->want, at + n);
                reader->used = NowNs();
                if (!reader->filling && reader->end < s.blocks && reader->end - reader->want < kLow)
                {
                    reader->filling = true;
                    g_work.Wake();
                }
                if (s.next && s.blocks - reader->want < kLow)
                {
                    if (Sound* const next = Of(sound->file->firstId + s.next - 1))
                        WantHead(*next);
                }
                continue;
            }

            // Not there yet.
            if (!g_started)
                break;
            if (!waitStart)
                waitStart = NowNs();
            const int64_t left = waitStart + kMostWaitNs - NowNs();
            if (left <= 0)
                break;
            if (at < headBlocks && !reader)
            {
                WantHead(*sound);
                g_ready.WaitFor(lock, left);
                continue;
            }
            if (!reader)
            {
                ++g_counts.jumps;
                reader = StartReader(*sound, at);
                if (!reader)
                    break;
            }
            reader->want = std::max(reader->want, at);
            reader->filling = true;
            reader->used = NowNs();
            ++reader->waiting;
            g_work.Wake();
            g_ready.WaitFor(lock, left);
            --reader->waiting;
        }
        stopWaiting();
        if (done < blocks && !sound->broken)
        {
            // Late: silence, and the sound stays in time.
            g_counts.late += blocks - done;
            for (uint32_t c = 0; c < s.channels; ++c)
                memset(out[c] + size_t(done) * kAdxBlockSamples * 4, 0, size_t(blocks - done) * kAdxBlockSamples * 4);
            done = blocks;
        }
        return done;
    }

    bool TakeMovie(uint32_t id, uint32_t block, uint32_t blocks, float* const* out)
    {
        Lock lock(g_mutex);
        Sound* const sound = Of(id);
        const uint32_t channels = sound ? sound->s->channels : 0, end = block + blocks;
        const auto silence = [&]
            {
                for (uint32_t c = 0; c < channels; ++c)
                    memset(out[c], 0, size_t(blocks) * kAdxBlockSamples * 4);
                return true;
            };
        if (!sound || !g_started || sound->broken || end > sound->s->blocks)
        {
            if (sound)
                sound->file->damaged = true;
            return silence();
        }

        const SoundFile::Sound& s = *sound->s;
        const uint32_t headBlocks = HeadBlocks(s);
        const int64_t now = NowNs();
        // All of it, or none: the head's part, then a reader's.
        const uint32_t fromHead = block < headBlocks ? std::min(end, headBlocks) - block : 0;
        bool there = fromHead == 0 || sound->headBlocks != 0;
        if (!there)
            WantHead(*sound);
        Reader* reader = nullptr;
        const uint32_t at = block + fromHead;
        // (from the first block on: what comes after the head is made while that plays)
        if (const uint32_t place = std::max(at, headBlocks); place < s.blocks)
        {
            const auto apart = [&](const Reader& r) { return std::abs(int64_t(r.want) - int64_t(place)); };
            for (auto& r : g_readers)
            {
                if (r->sound == sound && place >= r->first && place <= r->end + kNear && (!reader || apart(*r) < apart(*reader)))
                    reader = r.get();
            }
            if (!reader)
            {
                g_counts.jumps += place != headBlocks;
                reader = StartReader(*sound, place);
            }
            if (reader)
            {
                reader->used = now;
                reader->want = std::max(reader->want, place);
                // (`want` may be beyond `end`: signed, or such a reader would rest for ever)
                if (!reader->filling && reader->end < s.blocks && int64_t(reader->end) - int64_t(reader->want) < int64_t(kLow))
                {
                    reader->filling = true;
                    g_work.Wake();
                }
            }
            there = there && (at == end || (reader && reader->end >= end));
        }
        if (!there)
            return false;

        g_counts.blocks += blocks;
        g_counts.starts += block == 0;
        const size_t samples = size_t(sound->headBlocks) * kAdxBlockSamples, first = size_t(fromHead) * kAdxBlockSamples;
        for (uint32_t c = 0; c < channels; ++c)
        {
            if (fromHead)
            {
                const int16_t* const from = sound->head.data() + size_t(c) * samples + size_t(block) * kAdxBlockSamples;
                for (size_t i = 0; i < first; ++i)
                    out[c][i] = float(from[i]) / 32768.0f;
            }
            for (uint32_t b = at; b < end; ++b)
            {
                memcpy(out[c] + size_t(b - block) * kAdxBlockSamples, reader->ring[c].data() + size_t(b % kRingBlocks) * kAdxBlockSamples,
                    size_t(kAdxBlockSamples) * 4);
            }
        }
        if (reader)
            reader->want = std::max(reader->want, end);
        return true;
    }

    // A part of a piece is not there: whether it has been asked for long enough. For the piece as a whole: its other parts may well be there.
    static bool GiveUp(uint32_t id, uint32_t channel, uint32_t blocks)
    {
        Lock lock(g_mutex);
        Sound* const sound = Of(id);
        if (!sound)
            return true;
        Sound::Late& late = sound->late[channel != 0];
        const int64_t now = NowNs();
        if (late.since == 0 || now - late.last > kSharedNs)
        {
            late.since = now;
            ++g_counts.waits;
        }
        late.last = now;
        const double ms = Ms(now - late.since);
        g_counts.waitMost = std::max(g_counts.waitMost, ms);
        if (ms < kMovieGiveUpMs)
            return false;
        g_counts.late += blocks;
        return true;
    }

    // The whole piece is made.
    static void Came(uint32_t id, uint32_t channel)
    {
        Lock lock(g_mutex);
        Sound* const sound = Of(id);
        if (!sound || !sound->late[channel != 0].since)
            return;
        g_counts.waitMs += Ms(NowNs() - sound->late[channel != 0].since);
        sound->late[channel != 0] = {};
    }

    Piece MoviePiece(const uint8_t* in, uint32_t frames, uint32_t channels, int16_t* const* out, uint32_t* done)
    {
        // From the first frame on: tags of one kind, and in the layer that only has what is beyond full scale zeros between them. Something else
        // (the end mark, or the game's own blocks after a damaged place) ends the piece.
        const size_t frameBytes = size_t(channels) * kAdxBlockBytes;
        const auto silent = [&](uint32_t frame)
            {
                const uint8_t* const p = in + frame * frameBytes;
                return p[0] == 0 && memcmp(p, p + 1, frameBytes - 1) == 0;
            };
        uint32_t id = 0, block = 0, channel = 0, begin = 0;
        while (begin < frames && silent(begin))
            ++begin;
        if (begin == frames || !ParseSoundTag(in + begin * frameBytes, &id, &block, &channel) || (channel != 0 && channel != kRestChannel) ||
            (begin != 0 && channel == 0))
            return Piece::NotOurs; // (silence alone: the game's decoder does that)

        static thread_local std::vector<float> samples[2];
        for (uint32_t c = 0; c < channels; ++c)
            samples[c].assign(size_t(frames) * kAdxBlockSamples, 0.0f);
        uint32_t at = begin, taken = 0;
        while (at < frames)
        {
            if (channel != 0 && silent(at))
            {
                ++at;
                continue;
            }
            uint32_t kind, nextId, nextBlock;
            if (!ParseSoundTag(in + at * frameBytes, &id, &block, &kind) || kind != channel)
                break;
            uint32_t count = 1;
            while (at + count < frames && ParseSoundTag(in + (at + count) * frameBytes, &nextId, &nextBlock, &kind) && nextId == id &&
                nextBlock == block + count && kind == channel)
                ++count;
            float* const to[2] = { samples[0].data() + size_t(at) * kAdxBlockSamples, channels == 2 ? samples[1].data() + size_t(at) * kAdxBlockSamples : nullptr };
            uint32_t index = 0;
            const auto file = FindSound(id, &index);
            if (!file || !file->movie || file->sounds[index].channels != channels)
                break; // (silence, from the game's decoder or below)
            if (!TakeMovie(id, block, count, to) && !GiveUp(id, channel, count))
                return Piece::Later;
            taken = id;
            at += count;
        }
        if (at == 0)
            return Piece::NotOurs;
        if (taken)
            Came(taken, channel);

        const size_t total = size_t(at) * kAdxBlockSamples;
        for (uint32_t c = 0; c < channels; ++c)
        {
            for (size_t i = 0; i < total; ++i)
            {
                const int32_t whole = int32_t(std::lrint(std::clamp(samples[c][i], -4.0f, 4.0f) * 32768.0f));
                const int32_t held = std::clamp(whole, -32768, 32767);
                out[c][i] = int16_t(channel == 0 ? held : std::clamp(whole - held, -32768, 32767));
            }
        }
        *done = at;
        return Piece::Done;
    }

    bool OriginalBlocks(uint32_t id, uint32_t block, uint32_t blocks, uint8_t* to)
    {
        uint32_t index = 0;
        const auto file = FindSound(id, &index);
        if (!file || file->movie)
            return false;
        const SoundFile::Sound& s = file->sounds[index];
        if (block >= s.blocks || blocks > s.blocks - block)
            return false;
        const size_t frame = size_t(s.channels) * kAdxBlockBytes;
        return file->ReadOriginal(s.start + uint64_t(block) * frame, to, blocks * frame);
    }

    Counts GetCounts()
    {
        std::lock_guard lock(g_mutex);
        return g_counts;
    }
}
