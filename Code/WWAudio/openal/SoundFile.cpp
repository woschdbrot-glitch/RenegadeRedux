/*
** Command & Conquer Renegade(tm)
** Copyright 2026 OpenW3D Contributors.
**
** This program is free software: you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation, either version 3 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "SoundFile.h"

#include "ffactory.h"
#include "wwdebug.h"
#include "wwfile.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mpg123.h>

namespace
{
	constexpr int WAVE_PCM = 1;
	constexpr int WAVE_IMA_ADPCM = 0x11;
	constexpr int PIECE_SIZE = 16384;

	int Read16(const uint8_t *at) { return at[0] | (at[1] << 8); }
	int Read32(const uint8_t *at) { return int(uint32_t(at[0]) | (uint32_t(at[1]) << 8) | (uint32_t(at[2]) << 16) | (uint32_t(at[3]) << 24)); }

	void Add_Sample(std::vector<unsigned char> &samples, int value)
	{
		samples.push_back(static_cast<unsigned char>(value & 0xFF));
		samples.push_back(static_cast<unsigned char>((value >> 8) & 0xFF));
	}

	// The tables of the IMA ADPCM standard
	const int INDEX_CHANGE[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
	const int STEPS[89] = {
		7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
		130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
		1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132,
		7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
	};

	struct AdpcmState
	{
		int Value;
		int Index;

		int Next(int code)
		{
			const int step = STEPS[Index];
			int change = step >> 3;
			if (code & 1) change += step >> 2;
			if (code & 2) change += step >> 1;
			if (code & 4) change += step;
			Value = std::clamp((code & 8) ? Value - change : Value + change, -32768, 32767);
			Index = std::clamp(Index + INDEX_CHANGE[code & 7], 0, 88);
			return Value;
		}
	};

	ssize_t Read_MP3(void *file, void *buffer, size_t size)
	{
		return static_cast<FileClass *>(file)->Read(buffer, int(size));
	}

	off_t Seek_MP3(void *file, off_t offset, int whence)
	{
		// A relative step backwards goes wrong in BufferedFileClass (it drops its buffer first), so always seek from the start.
		FileClass *source = static_cast<FileClass *>(file);
		if (whence == SEEK_CUR) {
			offset += source->Tell();
		} else if (whence == SEEK_END) {
			offset += source->Size();
		}
		return source->Seek(int(offset), SEEK_SET);
	}
}

bool SoundFileClass::Open(const char *filename)
{
	Close();
	File = _TheFileFactory != nullptr ? _TheFileFactory->Get_File(filename) : nullptr;
	if (File == nullptr || !File->Is_Available() || !File->Open()) {
		Close();
		return false;
	}

	uint8_t start[12] = {};
	const int read = File->Read(start, sizeof(start));
	File->Seek(0, SEEK_SET);
	const bool wave = read == sizeof(start) && memcmp(start, "RIFF", 4) == 0 && memcmp(start + 8, "WAVE", 4) == 0;
	if (!(wave ? Open_Wave() : Open_MP3())) {
		WWRELEASE_SAY(("Sound file %s is of an unknown kind\n", filename));
		Close();
		return false;
	}
	return true;
}

void SoundFileClass::Close()
{
	if (MP3 != nullptr) {
		mpg123_close(MP3);
		mpg123_delete(MP3);
		MP3 = nullptr;
	}
	if (File != nullptr) {
		File->Close();
		_TheFileFactory->Return_File(File);
		File = nullptr;
	}
	Format = Rate = Channels = Bits = BlockSize = DataStart = DataSize = DataRead = Duration = 0;
}

bool SoundFileClass::Open_Wave()
{
	const int file_size = File->Size();
	int at = 12;
	uint8_t head[8];
	while (at + 8 <= file_size) {
		File->Seek(at, SEEK_SET);
		if (File->Read(head, sizeof(head)) != sizeof(head)) {
			break;
		}
		at += 8;
		const int size = std::clamp(Read32(head + 4), 0, file_size - at);		// some files claim more than they have
		if (memcmp(head, "fmt ", 4) == 0) {
			uint8_t format[16];
			if (size < 16 || File->Read(format, sizeof(format)) != sizeof(format)) {
				return false;
			}
			Format = Read16(format);
			Channels = Read16(format + 2);
			Rate = Read32(format + 4);
			BlockSize = Read16(format + 12);
			Bits = Read16(format + 14);
		} else if (memcmp(head, "data", 4) == 0) {
			DataStart = at;
			DataSize = size;
			break;
		}
		at += size + (size & 1);
	}

	const bool pcm = Format == WAVE_PCM && (Bits == 8 || Bits == 16);
	const bool adpcm = Format == WAVE_IMA_ADPCM && Bits == 4 && BlockSize > 4 * Channels;
	if (DataStart == 0 || Rate <= 0 || Channels < 1 || Channels > 2 || !(pcm || adpcm)) {
		return false;
	}

	int64_t frames = 0;
	if (pcm) {
		BlockSize = Channels * Bits / 8;
		frames = DataSize / BlockSize;
	} else {
		auto frames_in = [this](int bytes) { return bytes > 4 * Channels ? (bytes - 4 * Channels) * 2 / Channels + 1 : 0; };
		frames = int64_t(DataSize / BlockSize) * frames_in(BlockSize) + frames_in(DataSize % BlockSize);
	}
	Duration = int(frames * 1000 / Rate);
	Rewind();
	return true;
}

bool SoundFileClass::Open_MP3()
{
	static const bool ready = mpg123_init() == MPG123_OK;
	MP3 = ready ? mpg123_new(nullptr, nullptr) : nullptr;
	if (MP3 == nullptr) {
		return false;
	}
	mpg123_param(MP3, MPG123_ADD_FLAGS, MPG123_QUIET, 0.0);

	// 16 bits at whatever rate the file has
	const long *rates = nullptr;
	size_t count = 0;
	mpg123_rates(&rates, &count);
	mpg123_format_none(MP3);
	for (size_t index = 0; index < count; ++index) {
		mpg123_format(MP3, rates[index], MPG123_MONO | MPG123_STEREO, MPG123_ENC_SIGNED_16);
	}

	long rate = 0;
	int encoding = 0;
	mpg123_replace_reader_handle(MP3, Read_MP3, Seek_MP3, nullptr);
	if (mpg123_open_handle(MP3, File) != MPG123_OK || mpg123_getformat(MP3, &rate, &Channels, &encoding) != MPG123_OK || rate <= 0) {
		return false;
	}
	Rate = int(rate);
	const off_t frames = mpg123_length(MP3);
	Duration = frames > 0 ? int(int64_t(frames) * 1000 / Rate) : 0;
	return true;
}

void SoundFileClass::Rewind()
{
	if (MP3 != nullptr) {
		mpg123_seek(MP3, 0, SEEK_SET);
	} else if (File != nullptr) {
		File->Seek(DataStart, SEEK_SET);
		DataRead = 0;
	}
}

bool SoundFileClass::Decode(std::vector<unsigned char> &samples)
{
	if (MP3 != nullptr) {
		const size_t before = samples.size();
		samples.resize(before + PIECE_SIZE);
		size_t done = 0;
		int result = MPG123_NEW_FORMAT;
		while (result == MPG123_NEW_FORMAT && done == 0) {
			result = mpg123_read(MP3, samples.data() + before, PIECE_SIZE, &done);
		}
		samples.resize(before + done);
		return done > 0;
	}
	if (File == nullptr) {
		return false;
	}

	// Whole blocks, about a piece of them
	const int wanted = std::min(std::max(PIECE_SIZE / 4 / BlockSize, 1) * BlockSize, DataSize - DataRead);
	std::vector<uint8_t> data(std::max(wanted, 0));
	const int read = data.empty() ? 0 : File->Read(data.data(), wanted);
	if (read <= 0) {
		return false;
	}
	DataRead += read;

	if (Format == WAVE_IMA_ADPCM) {
		for (int at = 0; at < read; at += BlockSize) {
			Decode_ADPCM_Block(data.data() + at, std::min(BlockSize, read - at), samples);
		}
	} else if (Bits == 8) {
		for (int at = 0; at < read; ++at) {
			Add_Sample(samples, (data[at] - 128) * 256);
		}
	} else {
		samples.insert(samples.end(), data.begin(), data.begin() + read / BlockSize * BlockSize);
	}
	return true;
}

// A block starts with a sample and the step index of each channel. Then the channels take turns with 4 bytes, 8 samples.
void SoundFileClass::Decode_ADPCM_Block(const uint8_t *block, int size, std::vector<unsigned char> &samples) const
{
	if (size < 4 * Channels) {
		return;
	}
	AdpcmState state[2];
	for (int channel = 0; channel < Channels; ++channel) {
		state[channel].Value = int16_t(Read16(block + channel * 4));
		state[channel].Index = std::min<int>(block[channel * 4 + 2], 88);
		Add_Sample(samples, state[channel].Value);
	}
	for (int at = 4 * Channels; at + 4 * Channels <= size; at += 4 * Channels) {
		for (int index = 0; index < 8; ++index) {
			for (int channel = 0; channel < Channels; ++channel) {
				const int pair = block[at + channel * 4 + index / 2];
				Add_Sample(samples, state[channel].Next((index & 1) ? pair >> 4 : pair & 15));
			}
		}
	}
}
