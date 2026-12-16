#include "Archive.h"
#include "miniz_tinfl.h"
#include <fstream>

static Bytes Range(FileSystem::path const& P, uint64_t Offset, size_t Length)
{
	uintmax_t Size = FileSystem::file_size(P);

	if (Offset > Size || Length > Size - Offset || Length > 128u * 1024u * 1024u)
	{
		throw std::runtime_error("Invalid ZIP range");
	}

	std::ifstream F(FileIO::NativePath(P), std::ios::binary);
	F.seekg(Offset);
	Bytes Result(Length);

	if (Length && !F.read(reinterpret_cast<char*>(Result.data()), Length))
	{
		throw std::runtime_error("Cannot read ZIP");
	}

	return Result;
}

Archive::Archive(FileSystem::path P, std::function<bool(std::string const&)> Filter)
	: SourcePath(std::move(P))
{
	uintmax_t Size = FileSystem::file_size(SourcePath);

	if (Size < 22)
	{
		throw std::runtime_error("Truncated ZIP archive");
	}

	size_t Length = size_t(std::min<uint64_t>(Size, 65557));
	Bytes Tail = Range(SourcePath, Size - Length, Length);
	size_t End = Tail.size() - 22;

	while (BinaryData::U32(Tail, End) != 0x06054b50u ||
		End + 22 + BinaryData::U16(Tail, End + 20) != Tail.size())
	{
		if (!End)
		{
			throw std::runtime_error("ZIP directory not found");
		}

		--End;
	}

	uint64_t Count = BinaryData::U16(Tail, End + 10), Bytes = BinaryData::U32(Tail, End + 12),
			 Offset = BinaryData::U32(Tail, End + 16);

	if (BinaryData::U16(Tail, End + 4) || BinaryData::U16(Tail, End + 6))
	{
		throw std::runtime_error("Multi-volume ZIP is unsupported");
	}

	if (Count == 65535 || Bytes == 0xffffffffu || Offset == 0xffffffffu)
	{
		unsigned long long Eocd = Size - Length + End;

		if (Eocd < 20)
		{
			throw std::runtime_error("Invalid ZIP64 locator");
		}

		::Bytes Loc = Range(SourcePath, Eocd - 20, 20);

		if (BinaryData::U32(Loc, 0) != 0x07064b50u)
		{
			throw std::runtime_error("ZIP64 locator missing");
		}

		::Bytes Z = Range(SourcePath, BinaryData::U64(Loc, 8), 56);

		if (BinaryData::U32(Z, 0) != 0x06064b50u)
		{
			throw std::runtime_error("ZIP64 directory missing");
		}

		Count = BinaryData::U64(Z, 32);
		Bytes = BinaryData::U64(Z, 40);
		Offset = BinaryData::U64(Z, 48);
	}

	if (Bytes > 128ull * 1024 * 1024 || Count > 2000000)
	{
		throw std::runtime_error("ZIP directory exceeds limits");
	}

	::Bytes Directory = Range(SourcePath, Offset, size_t(Bytes));
	size_t Pos = 0;

	for (uint64_t N = 0; N < Count; ++N)
	{
		if (BinaryData::U32(Directory, Pos) != 0x02014b50u)
		{
			throw std::runtime_error("Invalid ZIP entry");
		}

		uint16_t Names = BinaryData::U16(Directory, Pos + 28), Extra = BinaryData::U16(Directory, Pos + 30),
				 Comment = BinaryData::U16(Directory, Pos + 32);

		if (Pos + 46ull + Names + Extra + Comment > Directory.size())
		{
			throw std::runtime_error("Truncated ZIP entry");
		}

		ZipEntry Entry;
		Entry.Name.assign(reinterpret_cast<char const*>(Directory.data() + Pos + 46), Names);
		Entry.Flags = BinaryData::U16(Directory, Pos + 8);
		Entry.Method = BinaryData::U16(Directory, Pos + 10);
		Entry.Crc = BinaryData::U32(Directory, Pos + 16);
		Entry.Compressed = BinaryData::U32(Directory, Pos + 20);
		Entry.Size = BinaryData::U32(Directory, Pos + 24);
		Entry.Offset = BinaryData::U32(Directory, Pos + 42);
		size_t X = Pos + 46 + Names, Xend = X + Extra;

		while (X + 4 <= Xend)
		{
			uint16_t Id = BinaryData::U16(Directory, X), Len = BinaryData::U16(Directory, X + 2);
			X += 4;

			if (X + Len > Xend)
			{
				throw std::runtime_error("Invalid ZIP extra data");
			}

			if (Id == 1)
			{
				size_t Z = X;

				if (Entry.Size == 0xffffffffu)
				{
					Entry.Size = BinaryData::U64(Directory, Z);
					Z += 8;
				}

				if (Entry.Compressed == 0xffffffffu)
				{
					Entry.Compressed = BinaryData::U64(Directory, Z);
					Z += 8;
				}

				if (Entry.Offset == 0xffffffffu)
				{
					Entry.Offset = BinaryData::U64(Directory, Z);
				}
			}

			X += Len;
		}

		if (!Filter || Filter(Entry.Name))
		{
			Entries.push_back(std::move(Entry));
		}

		Pos += 46ull + Names + Extra + Comment;
	}
}

Bytes Archive::Read(ZipEntry const& Entry) const
{
	if (Entry.Flags & 1)
	{
		throw std::runtime_error("Encrypted ZIP entry is unsupported");
	}

	if (Entry.Size > 64ull * 1024 * 1024 || Entry.Compressed > 64ull * 1024 * 1024)
	{
		throw std::runtime_error("ZIP item exceeds limit");
	}

	Bytes Header = Range(SourcePath, Entry.Offset, 30);

	if (BinaryData::U32(Header, 0) != 0x04034b50u)
	{
		throw std::runtime_error("ZIP local header missing");
	}

	Bytes Compressed = Range(SourcePath,
		Entry.Offset + 30 + BinaryData::U16(Header, 26) + BinaryData::U16(Header, 28),
		size_t(Entry.Compressed));
	Bytes Data;

	if (Entry.Method == 0)
	{
		Data = std::move(Compressed);
	}
	else if (Entry.Method == 8)
	{
		Data.resize(size_t(Entry.Size));
		size_t N =
			tinfl_decompress_mem_to_mem(Data.data(), Data.size(), Compressed.data(), Compressed.size(), 0);

		if (N != Data.size())
		{
			throw std::runtime_error("ZIP decompression failed: " + Entry.Name);
		}
	}
	else
	{
		throw std::runtime_error("Unsupported ZIP compression method");
	}

	if (Data.size() != Entry.Size || BinaryData::Crc32(Data) != Entry.Crc)
	{
		throw std::runtime_error("ZIP CRC mismatch: " + Entry.Name);
	}

	return Data;
}

void Archive::WriteZip(FileSystem::path const& P, std::vector<std::pair<std::string, Bytes>> const& Files)
{
	if (Files.size() > 65535)
	{
		throw std::runtime_error("Too many output files");
	}

	Bytes Out, Central;

	for (const std::pair<std::string, Bytes>& Pair : Files)
	{
		const std::string& EntryName = Pair.first;
		const Bytes& EntryData = Pair.second;

		if (EntryName.empty() || EntryName.front() == '/' || EntryName.find("..") != EntryName.npos ||
			EntryName.find('\\') != EntryName.npos || EntryName.size() > 65535 ||
			EntryData.size() > 0xffffffffu)
		{
			throw std::runtime_error("Invalid output archive path");
		}

		uint32_t Offset = uint32_t(Out.size()), Crc = BinaryData::Crc32(EntryData);
		BinaryData::Put32(Out, 0x04034b50);
		BinaryData::Put16(Out, 20);
		BinaryData::Put16(Out, 0x800);
		BinaryData::Put16(Out, 0);
		BinaryData::Put32(Out, 0);
		BinaryData::Put32(Out, Crc);
		BinaryData::Put32(Out, uint32_t(EntryData.size()));
		BinaryData::Put32(Out, uint32_t(EntryData.size()));
		BinaryData::Put16(Out, uint16_t(EntryName.size()));
		BinaryData::Put16(Out, 0);
		BinaryData::Append(Out, EntryName);
		BinaryData::Append(Out, EntryData);
		BinaryData::Put32(Central, 0x02014b50);
		BinaryData::Put16(Central, 20);
		BinaryData::Put16(Central, 20);
		BinaryData::Put16(Central, 0x800);
		BinaryData::Put16(Central, 0);
		BinaryData::Put32(Central, 0);
		BinaryData::Put32(Central, Crc);
		BinaryData::Put32(Central, uint32_t(EntryData.size()));
		BinaryData::Put32(Central, uint32_t(EntryData.size()));
		BinaryData::Put16(Central, uint16_t(EntryName.size()));
		BinaryData::Put16(Central, 0);
		BinaryData::Put16(Central, 0);
		BinaryData::Put16(Central, 0);
		BinaryData::Put16(Central, 0);
		BinaryData::Put32(Central, 0);
		BinaryData::Put32(Central, Offset);
		BinaryData::Append(Central, EntryName);
	}

	uint32_t Offset = uint32_t(Out.size());
	BinaryData::Append(Out, Central);
	BinaryData::Put32(Out, 0x06054b50);
	BinaryData::Put16(Out, 0);
	BinaryData::Put16(Out, 0);
	BinaryData::Put16(Out, uint16_t(Files.size()));
	BinaryData::Put16(Out, uint16_t(Files.size()));
	BinaryData::Put32(Out, uint32_t(Central.size()));
	BinaryData::Put32(Out, Offset);
	BinaryData::Put16(Out, 0);
	FileIO::AtomicWrite(P, Out, false);
}
