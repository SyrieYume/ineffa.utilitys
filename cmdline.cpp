module;

#include <print>
#include <charconv>
#include <expected>
#include <format>
#include <ranges>
#include <string>
#include <filesystem>
#include <algorithm>
#include <vector>
#include <variant>
#include <cassert>

export module ineffa.cmdline;

export namespace ineffa {
    class cmdline_parser;
}


template <typename T> 
concept supported_option_type = 
    std::same_as<std::decay_t<T>, std::string> ||
    std::same_as<std::decay_t<T>, int32_t> ||
    std::same_as<std::decay_t<T>, int64_t> ||
    std::same_as<std::decay_t<T>, double> ||
    std::same_as<std::decay_t<T>, bool>;


template <supported_option_type T>
auto constexpr type_name() -> std::string_view {
    using decay_type = std::decay_t<T>;
    if constexpr (std::is_same_v<decay_type, std::string>) return "string";
    if constexpr (std::is_same_v<decay_type, int32_t>) return "int";
    if constexpr (std::is_same_v<decay_type, int64_t>) return "int";
    if constexpr (std::is_same_v<decay_type, double>) return "double";
    if constexpr (std::is_same_v<decay_type, bool>) return "bool";
    else return "invalid_type";
}


template <supported_option_type T>
auto parse_string(std::string_view sv) -> std::expected<T, std::string> {
    using decay_type = std::decay_t<T>;

    if constexpr (std::is_same_v<decay_type, std::string>)
        return std::string(sv);

    else if constexpr (std::is_same_v<decay_type, bool>) {
        if (sv == "true") return true;
        if (sv == "false") return false;
        return std::unexpected(std::format("cannot convert '{}' to type bool", sv));
    }

    else {
        T result;
        if (auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), result); ec == std::errc())
            return result;
        else 
            return std::unexpected(std::format("cannot convert '{}' to type {}", sv, type_name<T>()));
    }
}


struct option_rule_t {
    std::string command_name = "";
    std::string long_name = "";
    std::string short_name = "";
    std::string description = "";
    std::variant<std::string, int32_t, int64_t, double, bool> default_value = "";
    bool required = false;
};


struct command_rule_t {
    std::string name;
    std::string description;
};

struct option_t {
    std::string_view name;
    std::string_view value;
    int name_pos;
    int value_pos;
};


struct rest_t {
    std::string_view value;
    int pos;
};


class ineffa::cmdline_parser {
public:
    cmdline_parser(const int argc, const char* const argv[]) {
        if (argc > 0) {
            auto path = std::filesystem::path(std::string_view(argv[0]));
            program_name = path.filename().string();
        }

        std::string_view current_option_name = "";
    
        for (int i = 1; i < argc; i++) {
            std::string_view arg = argv[i];

            if (arg.length() == 0)
                continue;

            if (arg[0] == '-') {
                if (!current_option_name.empty()) {
                    options.push_back({ current_option_name, "", i - 1, i });
                    current_option_name = "";
                }

                if (arg == "-" || arg == "--") {
                    errors.emplace_back(std::format("invalid option (pos = {}, arg = '{}')", i, arg));
                    continue;
                }

                if (arg[1] == '-') {
                    auto equal_sign_pos = arg.find('=');
                    if (equal_sign_pos != std::string_view::npos) {
                        std::string_view name = arg.substr(0, equal_sign_pos);
                        std::string_view value = arg.substr(equal_sign_pos + 1);

                        if (name.length() < 3 || value.empty())
                            errors.emplace_back(std::format("invalid option (pos = {}, arg = '{}')", i, arg));
                        
                        else options.push_back({ name, value, i, i });
                    } 
                    else 
                        current_option_name = arg;
                    continue;
                }

                if (arg.length() == 2) {
                    current_option_name = arg.substr(1);
                    continue;
                }
                
                else for (int j = 1; j < std::ssize(arg); j++)
                    options.push_back({arg.substr(j, 1), "", i, i});
            }

            else if (!current_option_name.empty()) {
                options.push_back({current_option_name, arg, i - 1, i });
                current_option_name = "";
            }

            else rests.push_back({arg, i});
        }

        if (current_option_name != "")
            options.push_back({current_option_name, "", argc - 1, argc - 1});
    }


    void add_command(std::string command_name, std::string description = "") {
        assert(command_name != "" && command_name[0] != '-');

        this->command_rules.push_back({
            .name = std::move(command_name),
            .description = std::move(description)
        });
    }


    template <supported_option_type T>
    void add_required(std::string_view command_name, std::string_view long_name, std::string_view short_name, std::string_view description = "") {
        add_option_rule<T>(command_name, long_name, short_name, description, true);
    }


    template <supported_option_type T>
    void add_optional(std::string_view command_name, std::string_view long_name, std::string_view short_name, std::string_view description = "", T default_value = T()) {
        add_option_rule<T>(command_name, long_name, short_name, description, false, default_value);
    }


    template <supported_option_type T>
    auto get_option(const std::string_view long_name, const std::string_view short_name) -> std::optional<T> {
        assert(long_name != "" && long_name.length() > 2 && long_name.starts_with("--") && long_name[2] != '-');
        assert(short_name == "" || (short_name.length() == 2 && short_name[0] == '-' && short_name[1] != '-'));

        auto it = std::ranges::find_if(options, [=](const option_t& opt) {
            return (opt.name == long_name) || (!short_name.empty() && opt.name[0] == short_name[1]);
        });

        if (it != options.end()) {
            if constexpr (std::is_same_v<std::decay_t<T>, bool>) {
                if (it->value == "")
                    return true;
            
                else if (it->value == "true") {
                    it->value = "";
                    return true;
                }

                else if (it->value == "false") {
                    it->value = "";
                    return false;
                }
                
                else if (it->name_pos == it->value_pos) {
                    errors.push_back(std::format("invalid option value for {}", it->name));
                    return std::nullopt;
                }

                else {
                    rests.push_back({it->value, it->value_pos});
                    it->value = "";
                    std::sort(rests.begin(), rests.end(), [](const rest_t& r1, const rest_t& r2) { return r1.pos < r2.pos; });
                    return true;
                }
            }

            if (it->value == "") {
                errors.push_back(std::format("missing option value for {}", long_name));
                return std::nullopt;
            }

            auto result_value = parse_string<T>(it->value);
            if (result_value.has_value())
                return result_value.value();
            else 
                errors.push_back(result_value.error());
        }

        else if constexpr (std::is_same_v<std::decay_t<T>, bool>)
            return false; 

        return std::nullopt;
    }


    auto get_command_name(const int expected_pos = 0) -> std::string {
        if (std::ssize(rests) < expected_pos + 1 || rests[expected_pos].pos != expected_pos + 1)
            return "";

        auto it = std::ranges::find_if(command_rules, [&](const command_rule_t& r) { return r.name == rests[expected_pos].value; });
        
        if (it != command_rules.end()) {
            rests.erase(rests.begin() + expected_pos);
            return it->name;
        }

        return "";
    }


    auto get_arguments(std::string_view description = "") -> std::vector<std::string_view> {
        arguments_descrption = description;
        auto rests_to_values = std::views::transform([](rest_t& r) -> std::string_view { return r.value; });
        return rests | rests_to_values | std::ranges::to<std::vector>();
    }


    template <supported_option_type T>
    T required(std::string_view long_name, std::string_view short_name, std::string_view description = "") {
        add_option_rule<T>("", long_name, short_name, description, true);

        auto opt = get_option<T>(long_name, short_name);
        if (opt.has_value())
            return opt.value();

        errors.push_back(std::format("missing required option: {}", long_name));
        return T();
    }


    template <supported_option_type T = bool>
    T optional(std::string_view long_name, std::string_view short_name, std::string_view description = "", T default_value = T()) {
        add_option_rule<T>("", long_name, short_name, description, false, default_value);
        return get_option<T>(long_name, short_name).value_or(default_value);
    }


    auto generated_usage() const -> std::string {
        auto generate_option_usage = [](const std::vector<option_rule_t>& option_rules, std::string_view title, std::string_view command_name) -> std::string {
            std::string result;
            
            auto rules = option_rules | std::views::filter([=](const option_rule_t& r){ return r.command_name == command_name; });
            if (rules.empty())
                return result;

            size_t max_long_name_len = std::ranges::max(rules | std::views::transform([](const option_rule_t& r){ return r.long_name.length(); }));
            size_t max_short_name_len = std::ranges::max(rules | std::views::transform([](const option_rule_t& r){ return r.short_name.length(); }));

            result.append(title);
            for (const option_rule_t& r : rules) {
                result.append(std::format("\n {0:{1}}{2} {3:<{4}} {5}", 
                    r.short_name, 
                    max_short_name_len,
                    r.short_name.empty() ? ' ' : ',', 
                    r.long_name, 
                    max_long_name_len + 4, 
                    r.description
                ));

                std::visit([&](const supported_option_type auto& value) {
                    if constexpr (type_name<decltype(value)>() != "bool")
                        result.append(std::format(" ({} [{}])", type_name<decltype(value)>(), r.required ? "required" : std::format("={}", value)));
                }, r.default_value);
            }

            return result;
        };

        std::string brief_usage = std::format("{}{}{} {}", 
            program_name, 
            command_rules.empty() ? "" : " [command]",
            option_rules.empty() ? "" : " [options]...",
            arguments_descrption.empty() ? "[arguments]..." : arguments_descrption
        );

        std::string global_options_usage = generate_option_usage(option_rules, "options:", "");

        std::string commands_usage = std::format("{}{}",
            command_rules.empty() ? "" : "commands: \n",
            command_rules
                | std::views::transform([](const command_rule_t& r){ return std::format("  {}: {}", r.name, r.description); })
                | std::views::join_with('\n')
                | std::ranges::to<std::string>()
        );
            
        std::string command_options_usage = 
            command_rules
                | std::views::transform([&](const command_rule_t& r){ return generate_option_usage(option_rules, r.name + " options:", r.name); })
                | std::views::filter([&](const std::string& s){ return !s.empty(); })
                | std::views::join_with(std::string_view("\n\n"))
                | std::ranges::to<std::string>();

        return std::array<std::string_view, 4> { brief_usage, global_options_usage, commands_usage, command_options_usage } 
            | std::views::filter([&](const std::string_view s){ return !s.empty(); })
            | std::views::join_with(std::string_view("\n\n")) 
            | std::ranges::to<std::string>();
    }
    
private:
    template <supported_option_type T>
    void add_option_rule(std::string_view command_name, std::string_view long_name, std::string_view short_name, std::string_view description, bool required, T default_value = T()) {
        assert(long_name != "" && long_name.length() > 2 && long_name.starts_with("--") && long_name[2] != '-');
        assert(short_name == "" || (short_name.length() == 2 && short_name[0] == '-' && short_name[1] != '-'));

        std::vector<option_rule_t>::iterator rule_it = std::ranges::find_if(option_rules, [=](const option_rule_t& rule) {
            return (rule.command_name == command_name) && (rule.long_name == long_name);
        });

        assert(rule_it == option_rules.end() && "this rule has already been added");

        option_rules.push_back({
            .command_name = std::string(command_name),
            .long_name = std::string(long_name),
            .short_name = std::string(short_name),
            .description = std::string(description),
            .default_value = default_value,
            .required = required,
        });
    }

private:
    std::string program_name;
    std::string arguments_descrption;
    std::vector<command_rule_t> command_rules;
    std::vector<option_rule_t> option_rules;
    std::vector<option_t> options;
    std::vector<rest_t> rests;

public:
    std::vector<std::string> errors;
};


[[maybe_unused]] void example(int argc, char* argv[]) {
    ineffa::cmdline_parser args(argc, argv);
    args.add_command("build", "build video");

    args.add_required<std::string>("build", "--build-option", "", "build option 1 test");
    args.add_required<std::string>("build", "--help", "", "build help");

    std::string outputPath = args.optional<std::string>("--output", "-o", "output data path", "output.dat");
    [[maybe_unused]] int outputWidth = args.required<int>("--width", "", "width of output");
    [[maybe_unused]] int outputHeight = args.required<int>("--height", "", "height of output");
    [[maybe_unused]] int fps = args.optional<int>("--fps", "", "fps of output", 30);
    [[maybe_unused]] bool isPlay = args.required<bool>("--play", "", "play the generated data");

    bool isHelp = args.required<bool>("--help", "-?", "print help");

    std::vector<std::string_view> inputFile = args.get_arguments("input_video.mp4");

    if (isHelp) {
        std::println("Usage: {}", args.generated_usage());
        return;
    }

    if (!args.errors.empty()) {
        std::println("errors in parse command line:");
        for (auto& err : args.errors)
            std::println("{}", err);
        return;
    }
}