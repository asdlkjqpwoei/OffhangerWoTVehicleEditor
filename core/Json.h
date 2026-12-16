#pragma once
#include "../third_party/json/json.hpp"
#include "Pickle.h"
using Json = nlohmann::ordered_json;

class SaveJson final
{
	public:
		SaveJson() = delete;

		static ValuePtr Read(Bytes const& Bytes);
		static Bytes Write(ValuePtr const& Value);

		static ValuePtr FromJson(Json const& Json);
		static Json ToJson(ValuePtr const& Value);
};
