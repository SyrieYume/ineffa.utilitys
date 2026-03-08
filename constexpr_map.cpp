module;

#include <optional>
#include <array>
#include <stdexcept>
#include <string_view>

export module ineffa.constexpr_map;

export import ineffa.hash;

export namespace ineffa {
template <typename Key, typename Value, typename Hash = ineffa::hash<Key>>
requires hashable<Hash, Key>
struct constexpr_map_base {
    struct ctrl_slot_t {
        static constexpr uint32_t EMPTY_DIB = std::numeric_limits<uint32_t>::max();

        uint32_t hash = 0;
        uint32_t dib = EMPTY_DIB;  // Distance from Initial Bucket

        constexpr bool is_empty() const noexcept {
            return dib == EMPTY_DIB;
        }
    };

    struct kv_slot_t {
        std::pair<Key, Value> kv;

        constexpr auto key() const noexcept -> const Key& { return kv.first; }
        constexpr auto value() const noexcept -> const Value& { return kv.second; }
    };

    static constexpr auto find(
        const Key& key,
        const ctrl_slot_t* __restrict ctrl_slots,
        const kv_slot_t* __restrict kv_slots,
        uint32_t capacity) noexcept -> std::optional<Value> {
        const uint32_t hash = Hash{}(key);
        uint32_t dib = 0;
        uint32_t idx = ((uint64_t)hash * (uint64_t)capacity) >> 32;

        while (!ctrl_slots[idx].is_empty()) {
            if (ctrl_slots[idx].hash == hash && kv_slots[idx].key() == key)
                return kv_slots[idx].value();

            if (ctrl_slots[idx].dib < dib)
                break;

            idx = idx + 1 == capacity ? 0 : idx + 1;
            dib++;
        }

        return std::nullopt;
    }

    static constexpr auto find_key(
        const Value& value,
        const ctrl_slot_t* __restrict ctrl_slots,
        const kv_slot_t* __restrict kv_slots,
        int32_t capacity) noexcept -> std::optional<Key> {
            for (int32_t i = 0; i < capacity; i++)
                if (!ctrl_slots[i].is_empty() &&  value == kv_slots[i].value())
                    return kv_slots[i].key();
            return std::nullopt;
    }
};


template <typename Key, typename Value, size_t N, typename Hash = ineffa::hash<Key>>
requires hashable<Hash, Key>
class constexpr_map {
public:
    static constexpr int32_t capacity = N * 8 / 7;

    consteval constexpr_map(const std::pair<Key, Value>(&init_list)[N]) {
        for (const auto& [key, value] : init_list) {
            typename Base::ctrl_slot_t ctrl_slot = { .hash = (uint32_t)Hash{}(key), .dib = 0 };
            typename Base::kv_slot_t kv_slot = {{ key, value }};
            int32_t idx = ((int64_t)ctrl_slot.hash * (int64_t)capacity) >> 32;

            while (true) {
                if (ctrl_slots_[idx].is_empty()) {
                    ctrl_slots_[idx] = ctrl_slot;
                    kv_slots_[idx] = std::move(kv_slot);
                    break;
                }

                if (ctrl_slots_[idx].hash == ctrl_slot.hash && kv_slots_[idx].key() == kv_slot.key()) [[unlikely]]
                    throw std::logic_error("duplicate keys are not allowed");

                if (ctrl_slots_[idx].dib < ctrl_slot.dib) {
                    std::swap(ctrl_slots_[idx], ctrl_slot);
                    std::swap(kv_slots_[idx], kv_slot);
                }

                idx = idx + 1 == capacity ? 0 : idx + 1;
                ctrl_slot.dib++;
            }
        }
    }

    constexpr auto operator()(const Key& key) const noexcept -> std::optional<Value> {
        return Base::find(key, ctrl_slots_.data(), kv_slots_.data(), capacity);
    }

    constexpr auto find_key(const Value& value) const noexcept -> std::optional<Key> {
        return Base::find_key(value, ctrl_slots_.data(), kv_slots_.data(), capacity);
    }

    consteval auto operator[](const Key& key) const -> Value {
        if (auto opt = (*this)(key); opt.has_value()) [[likely]]
            return opt.value();
        throw std::out_of_range("key not found in this map");
    }
    
private:
    using Base = constexpr_map_base<Key, Value, Hash>;

    std::array<typename Base::ctrl_slot_t, capacity> ctrl_slots_ = {};
    std::array<typename Base::kv_slot_t, capacity> kv_slots_ = {};
};

template <typename Key, typename Value, size_t N, typename Hash = ineffa::hash<Key>>
consteval auto make_constexpr_map(const std::pair<Key, Value>(&init_list)[N]) {
    return constexpr_map<Key, Value, N, Hash>(init_list);
}

template <typename Key, typename Value, size_t N, typename Hash = ineffa::hash<Key>>
consteval auto make_constexpr_map(const Key (&keys)[N]) {
    return [&]<std::size_t... Is>(std::index_sequence<Is...>) {
        std::pair<Key, Value> init_list[N] = {
            { keys[Is], static_cast<Value>(Is) }...
        };
        return constexpr_map<Key, Value, N, Hash>(init_list);
    }(std::make_index_sequence<N>{});
}

}; // namespace ineffa
