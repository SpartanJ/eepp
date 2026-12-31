#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace ecode {

struct LLMCacheConfiguration {
	int maxCacheAnchors;
	int minTotalToken;
	bool shouldSpeculate;
};

enum class LLMReasoningType : std::uint8_t { None, Toggle, Effort, TokenBudget };

struct LLMReasoningConfiguration {
	std::vector<std::string> efforts;
	std::uint32_t minBudgetTokens{ 0 };
	std::uint32_t maxBudgetTokens{ 0 };
	LLMReasoningType type{ LLMReasoningType::None };

	bool operator==( const LLMReasoningConfiguration& ) const = default;
};

struct LLMModel {
	std::size_t hash{ 0 };
	std::string name;
	std::string provider;
	std::optional<std::string> displayName;
	std::optional<std::size_t> maxTokens;
	std::optional<std::size_t> maxOutputTokens;
	std::optional<double> defaultTemperature;
	std::optional<LLMCacheConfiguration> cacheConfiguration;
	std::optional<LLMReasoningConfiguration> reasoningConfiguration;
	bool isEphemeral{ false };
	bool cheapest{ false };
	bool reasoning{ false };
	bool toolCalling{ false };
};

struct LLMProvider {
	bool enabled{ true };
	bool openApi{ false };
	std::string name;
	std::optional<std::string> displayName;
	std::string apiUrl;
	std::optional<std::string> fetchModelsUrl;
	std::optional<int> version;
	std::vector<std::string> apiKeyEnvVars;
	std::vector<LLMModel> models;
};

using LLMProviders = std::map<std::string, LLMProvider>;

struct LLMToolCall {
	std::string id;
	std::string name;
	// JSON object, kept as the model wrote it.
	std::string arguments;
};

struct ACPAgent {
	bool enabled{ true };
	std::string name;
	std::string command;
	std::vector<std::string> args;
	std::unordered_map<std::string, std::string> environment;
};

using ACPAgents = std::map<std::string, ACPAgent>;

} // namespace ecode
