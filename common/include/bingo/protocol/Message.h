
#ifndef BINGO_MESSAGE_H
#define BINGO_MESSAGE_H

#include "bingo/protocol/MessageTypes.h"

#include <cstdint>
#include <cstddef>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace bingo::protocol {

    struct Message {
        static constexpr std::uint32_t CURRENT_VERSION = 1;
        static constexpr std::size_t MAX_PLAYER_NAME_LENGTH = 20;

        std::uint32_t version = CURRENT_VERSION;
        MessageType type = MessageType::ERROR_MESSAGE;
        std::uint64_t requestId = 0;
        nlohmann::json payload = nlohmann::json::object();

        nlohmann::json toJson() const;

        std::string serialize() const;

        static std::optional<Message> fromJson(
            const nlohmann::json& json,
            std::string& error
        );

        static std::optional<Message> deserialize(
            const std::string& data,
            std::string& error
        );
    };

}

#endif
