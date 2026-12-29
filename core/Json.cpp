#include "Json.h"
#include <set>

static Json JsonSequence(ValuePtr const& P, std::set<Value const*>& Seen, unsigned Depth);

static Json JsonValue(ValuePtr const& P, std::set<Value const*>& Seen, unsigned Depth)
{
	if (!P || Depth > 128 || Seen.contains(P.get()))
	{
		throw std::runtime_error("JSON cannot represent this cyclic save graph");
	}

	switch (P->Kind)
	{
		case ValueKind::None:
		{
			return nullptr;
		}
		case ValueKind::Boolean:
		{
			return bool(P->Integer);
		}
		case ValueKind::Integer:
		{
			return P->Integer;
		}
		case ValueKind::Real:
		{
			return P->Real;
		}
		case ValueKind::Long:
		{
			if (P->LongBytes.size() <= 8)
			{
				return P->AsInt();
			}

			if (P->LongBytes.size() == 9 && !P->LongBytes.back())
			{
				return BinaryData::U64(P->LongBytes, 0);
			}

			throw std::runtime_error("Integer exceeds JSON 64-bit range");
		}
		case ValueKind::Unicode:
		{
			return P->Text;
		}
		case ValueKind::Bytes:
		{
			return P->Text;
		}
		case ValueKind::List:
		{
			return JsonSequence(P, Seen, Depth);
		}
		case ValueKind::Tuple:
		{
			return JsonSequence(P, Seen, Depth);
		}
		case ValueKind::Dictionary:
		{
			Seen.insert(P.get());
			Json O = Json::object();

			for (const std::pair<ValuePtr, ValuePtr>& Pair : P->Pairs)
			{
				const ValuePtr& EntryKey = Pair.first;
				const ValuePtr& EntryValue = Pair.second;

				O[EntryKey->Display()] = JsonValue(EntryValue, Seen, Depth + 1);
			}

			Seen.erase(P.get());
			return O;
		}
		default:
		{
			throw std::runtime_error("Cannot convert a Python object into a JSON save");
		}
	}
}

static Json JsonSequence(ValuePtr const& P, std::set<Value const*>& Seen, unsigned Depth)
{
	Seen.insert(P.get());
	Json A = Json::array();

	for (const std::shared_ptr<Value>& C : P->Items)
	{
		A.push_back(JsonValue(C, Seen, Depth + 1));
	}

	Seen.erase(P.get());
	return A;
}

ValuePtr SaveJson::Read(Bytes const& Bytes)
{
	return SaveJson::FromJson(Json::parse(Bytes));
}

Bytes SaveJson::Write(ValuePtr const& P)
{
	std::string S = SaveJson::ToJson(P).dump(2);
	S += '\n';
	return Bytes(S.begin(), S.end());
}

ValuePtr SaveJson::FromJson(Json const& J)
{
	if (J.is_null())
	{
		return Value::Make(ValueKind::None);
	}

	if (J.is_boolean())
	{
		ValuePtr P = Value::Make(ValueKind::Boolean);
		P->Integer = J.get<bool>();
		return P;
	}

	if (J.is_number_unsigned() && J.get<uint64_t>() > uint64_t(INT64_MAX))
	{
		ValuePtr P = Value::Make(ValueKind::Long);
		BinaryData::Put64(P->LongBytes, J.get<uint64_t>());
		P->LongBytes.push_back(0);
		return P;
	}

	if (J.is_number_integer())
	{
		return Value::Number(J.get<int64_t>());
	}

	if (J.is_number_float())
	{
		ValuePtr P = Value::Make(ValueKind::Real);
		P->Real = J.get<double>();
		return P;
	}

	if (J.is_string())
	{
		ValuePtr P = Value::Make(ValueKind::Unicode);
		P->Text = J.get<std::string>();
		return P;
	}

	if (J.is_array())
	{
		ValuePtr P = Value::MakeList();

		for (const Json& V : J)
		{
			P->Items.push_back(SaveJson::FromJson(V));
		}

		return P;
	}

	ValuePtr P = Value::Make(ValueKind::Dictionary);

	for (nlohmann::detail::iter_impl<const Json> It = J.begin(); It != J.end(); ++It)
	{
		ValuePtr K = Value::Make(ValueKind::Unicode);
		K->Text = It.key();
		P->Pairs.emplace_back(K, SaveJson::FromJson(It.value()));
	}

	return P;
}

Json SaveJson::ToJson(ValuePtr const& P)
{
	std::set<Value const*> Seen;
	return JsonValue(P, Seen, 0);
}
