#pragma once
#include "Common.h"

enum class GameCacheMethod
{
	Unchanged,
	Invalidated
};

struct GameCacheResult
{
		GameCacheMethod Method = GameCacheMethod::Unchanged;
		std::string Detail;
};

// Retain the cache preimage until the enclosing XML transaction is committed.
// Invalidation touches only data.wgpdc and never starts the game or executes game scripts.
class GameDataCache
{
		FileSystem::path Path;
		std::optional<Bytes> Before;
		std::optional<std::string> ExpectedHash;
		bool Changed{};

	protected:
		void CheckCurrent() const;
		std::optional<std::string> Fingerprint() const;

	public:
		explicit GameDataCache(FileSystem::path const& GameRoot);

		GameCacheResult Refresh(std::function<void(std::string const&)> const& Report = {});
		void Restore();
};
