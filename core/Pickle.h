#pragma once
#include "Common.h"
enum class ValueKind
{
	None,
	Boolean,
	Integer,
	Long,
	Real,
	Bytes,
	Unicode,
	List,
	Tuple,
	Dictionary,
	Global,
	Reduce,
	NewObject
};
struct Value;
using ValuePtr = std::shared_ptr<Value>;

struct Value
{
		ValueKind Kind = ValueKind::None;
		int64_t Integer{};
		double Real{};
		std::string Text;
		Bytes LongBytes;
		std::vector<ValuePtr> Items;
		std::vector<std::pair<ValuePtr, ValuePtr>> Pairs;
		ValuePtr State;

		static ValuePtr FromBytes(Bytes const& Bytes);
		static ValuePtr FromBytes(std::string const& Text);
		static ValuePtr Make(ValueKind Kind);
		static ValuePtr MakeList(size_t NoneCount = 0);
		static ValuePtr Number(int64_t Value);

		ValuePtr Get(std::string const& Key) const;
		ValuePtr Get(int64_t Key) const;
		void Set(std::string const& Key, ValuePtr Value);
		void Set(int64_t Key, ValuePtr Value);

		int64_t AsInt(int64_t Fallback = 0) const;
		std::string Display() const;

		ValuePtr Edited(std::string const& Input) const;
		bool ScalarEditable() const;
};

struct SaveProperty
{
		std::string Path;
		std::vector<size_t> Address;
		ValuePtr CurrentValue;
};

class Pickle final
{
	public:
		Pickle() = delete;

		static ValuePtr Read(Bytes const& Data, uint64_t MaximumStringSize = 64ull * 1024 * 1024);
		static Bytes Write(ValuePtr const& Root);

		static bool Equal(ValuePtr const& A, ValuePtr const& B);
		static std::vector<SaveProperty> Properties(ValuePtr const& Root, std::string const& Search = {});
};
