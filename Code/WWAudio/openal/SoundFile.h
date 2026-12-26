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

#pragma once

#include <cstdint>
#include <vector>

class FileClass;
struct mpg123_handle_struct;

/*
** Reads the kinds of sound file the game has, for builds without FFmpeg: WAV with plain samples (8 or 16 bits)
** or IMA ADPCM, and MP3. Always gives 16 bit samples, in one or two channels.
*/
class SoundFileClass
{
public:
	SoundFileClass() = default;
	~SoundFileClass() { Close(); }
	SoundFileClass(const SoundFileClass &) = delete;
	SoundFileClass &operator=(const SoundFileClass &) = delete;

	bool Open(const char *filename);
	void Close();
	void Rewind();
	// Adds the next piece of sound to the end of samples; false at the end of the file.
	bool Decode(std::vector<unsigned char> &samples);

	bool Has_Audio() const { return Rate > 0 && Channels > 0; }
	int Get_Duration() const { return Duration; }		// milliseconds
	int Get_Sample_Rate() const { return Rate; }
	int Get_Num_Channels() const { return Channels; }

private:
	bool Open_Wave();
	bool Open_MP3();
	void Decode_ADPCM_Block(const uint8_t *block, int size, std::vector<unsigned char> &samples) const;

	FileClass *File = nullptr;
	mpg123_handle_struct *MP3 = nullptr;
	int Format = 0;				// of a WAV
	int Rate = 0;
	int Channels = 0;
	int Bits = 0;
	int BlockSize = 0;
	int DataStart = 0;
	int DataSize = 0;
	int DataRead = 0;
	int Duration = 0;
};
