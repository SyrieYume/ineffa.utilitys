module;

#include <memory>
#include <mutex>
#include <string_view>
#include <format>
#include <chrono>
#include <cstdio>
#include <cassert>

export module ineffa.log;

export namespace ineffa::log {
    enum class log_level : uint32_t { 
        Debug = 0, 
        Info  = 1, 
        Warn  = 2, 
        Error = 3, 
        Fatal = 4,
    };
    
    constexpr auto log_level_to_string(log::log_level level) -> std::string_view {
        switch (level) {
            case log_level::Debug: return "DEBUG";
            case log_level::Info:  return "INFO";
            case log_level::Warn:  return "WARN";
            case log_level::Error: return "ERROR";
            case log_level::Fatal: return "FATAL";
            default: return "UNKNOWN";
        }
    }

    struct sink_interface {
        virtual ~sink_interface() = default;
        virtual void log(std::string_view msg) = 0;
        virtual void flush() = 0;
    };

    struct console_sink : public sink_interface {
        void log(std::string_view msg) noexcept override { 
            fwrite(msg.data(), sizeof(char), msg.length(), stdout); 
        }

        void flush() noexcept override { 
            fflush(stdout); 
        };
    };

    auto default_formatter(std::vector<char>& buffer, log_level level, std::string_view msg) -> size_t {
        namespace chrono = std::chrono;
        static const chrono::time_zone* time_zone = chrono::current_zone();
        
        auto current_time = chrono::zoned_time(time_zone, chrono::time_point_cast<chrono::milliseconds>(chrono::system_clock::now()));
        std::string_view level_str = log_level_to_string(level);
        size_t total_str_len = msg.size() + 24;

        buffer.reserve(total_str_len);
        std::format_to(buffer.data(), "[{:%H:%M:%S}] [{:5}] {}\n", current_time, level_str, msg);

        return total_str_len;
    }

    auto console_formatter(std::vector<char>& buffer, ineffa::log::log_level level, std::string_view msg) -> size_t {
        namespace chrono = std::chrono;
        static const chrono::time_zone* time_zone = chrono::current_zone();
        
        auto current_time = chrono::zoned_time(time_zone, chrono::time_point_cast<chrono::milliseconds>(chrono::system_clock::now()));

        std::string_view level_str = ineffa::log::log_level_to_string(level);
        std::string_view color_code = [](log_level level) -> std::string_view {
            switch (level) {
                case log_level::Debug: return "\x1b[36m";
                case log_level::Info:  return "\x1b[32m";
                case log_level::Warn:  return "\x1b[33m";
                case log_level::Error: return "\x1b[31m";
                case log_level::Fatal: return "\x1b[35m";
                default:               return "\x1b[0m";
            }
        }(level);

        buffer.reserve(msg.size() + 64);

        auto end = std::format_to(buffer.data(), 
            "\x1b[90m" "{:%H:%M:%S}" "{}" " {:5}" "\x1b[0m" " {}\n", 
            current_time, color_code, level_str, msg
        );

        return end - buffer.data();
    }


    template <log::log_level compile_time_log_level>
    class logger {
    public:
        using formatter_type = size_t(*)(std::vector<char>& buffer, log_level level, std::string_view msg);

        void set_runtime_log_level(const log_level new_level) {
            assert(new_level >= compile_time_log_level);
            this->runtime_log_level = new_level;
        }

        void set_formatter(formatter_type formatter) { 
            assert(formatter != nullptr);
            this->formatter = formatter; 
        };

        template <typename T, typename... Args>
        requires std::is_base_of_v<sink_interface, T> && (!std::is_same_v<sink_interface, std::decay_t<T>>)
        void set_sink(Args&&... args) { 
            this->sink = std::make_unique<T>(std::forward<Args>(args)...); 
        };

        template <class... Args>
        void info(const std::format_string<Args...> fmt, Args&&... args) {
            if constexpr (log_level::Info >= compile_time_log_level)
                this->log_impl(log_level::Info, fmt, std::forward<Args>(args)...);
        }

        void info(const std::string_view message) {
            if constexpr (log_level::Info >= compile_time_log_level)
                this->log_impl(log_level::Info, message);
        }
        
        template <class... Args>
        void error(const std::format_string<Args...> fmt, Args&&... args) {
            if constexpr (log_level::Error >= compile_time_log_level)
                this->log_impl(log_level::Error, fmt, std::forward<Args>(args)...);
        }

        template <class... Args>
        void debug(const std::format_string<Args...> fmt, Args&&... args) {
            if constexpr (log_level::Debug >= compile_time_log_level)
                this->log_impl(log_level::Debug, fmt, std::forward<Args>(args)...);
        }

        template <class... Args>
        void warn(const std::format_string<Args...> fmt, Args&&... args) {
            if constexpr (log_level::Warn >= compile_time_log_level)
                this->log_impl(log_level::Warn, fmt, std::forward<Args>(args)...);
        }

        template <class... Args>
        void fatal(const std::format_string<Args...> fmt, Args&&... args) {
            if constexpr (log_level::Fatal >= compile_time_log_level)
                this->log_impl(log_level::Fatal, fmt, std::forward<Args>(args)...);
        }

    private:
        template <class... Args>
        void log_impl(const log::log_level level, const std::format_string<Args...> fmt, Args&&... args) {
            if (level < this->runtime_log_level)
                return;

            size_t msg_length = std::formatted_size(fmt, std::forward<Args>(args)...);
            msg_buffer.reserve(msg_length);
            std::format_to(msg_buffer.data(), fmt, std::forward<Args>(args)...);

            this->log_impl(level, std::string_view(msg_buffer.data(), msg_length));
        }

        void log_impl(const log::log_level level, const std::string_view message) {
            if (level < this->runtime_log_level)
                return;

            formatter_buffer.clear();
            size_t log_length = formatter(formatter_buffer, level, message);
            
            {
                std::lock_guard lock(log_mutex);
                sink->log(std::string_view(formatter_buffer.data(), log_length));
                sink->flush();
            }
        }

    private:
        thread_local inline static std::vector<char> msg_buffer = std::vector<char>(40);
        thread_local inline static std::vector<char> formatter_buffer = std::vector<char>(40);

        std::mutex log_mutex;
        std::unique_ptr<sink_interface> sink = std::make_unique<log::console_sink>();
        formatter_type formatter = default_formatter;

        log::log_level runtime_log_level = compile_time_log_level;
    };
};



[[maybe_unused]] void static example() {
    namespace log = ineffa::log;

    auto logger = ineffa::log::logger<log::log_level::Debug>();
    logger.set_runtime_log_level(log::log_level::Debug);
    logger.set_formatter(log::default_formatter);
    logger.set_sink<log::console_sink>();

    logger.info("Ineffa.log");
    logger.info("Hello, {}!", "Inefa");
    logger.error("This is an Error Message");
}