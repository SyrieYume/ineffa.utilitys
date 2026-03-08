module;

#include <format>
#include <filesystem>
#include <iterator>
#include <memory>
#include <span>
#include <string_view>
#include <utility>
#include <asio.hpp>

export module ineffa.http_server;

export import ineffa.flat_hash_map;
export import ineffa.constexpr_map;

namespace net = asio;
using net::awaitable;
using net::use_awaitable;

export namespace ineffa::http_server {

constexpr auto status_texts = ineffa::make_constexpr_map<int, std::string_view> ({
    { 200, "OK" },
    { 400, "Bad Request" },
    { 404, "Not Found" },
    { 500, "Internal Server Error" }
});

constexpr auto mime_types = ineffa::make_constexpr_map<std::string_view, std::string_view> ({
    { ".html", "text/html" },
    { ".css",  "text/css" },
    { ".js",   "application/javascript" },
    { ".json", "application/json" },
    { ".ttf",  "font/ttf" },
    { ".jpg",  "image/jpeg" },
    { ".png",  "image/png" },
    { ".gif",  "image/gif" },
    { ".svg",  "image/svg+xml" },
    { ".ico",  "image/x-icon" },
    { ".mp3",  "audio/mpeg" }
});

class server_t;

struct request_t {
    std::string_view path;
    std::string_view querys;
    std::string_view version;
    std::string_view headers;
private:
    std::vector<char> buffer;
    net::ip::tcp::socket& socket;
    uint32_t header_size = 0;
public:
    uint8_t method = methods["Unknown"];

    explicit request_t(net::ip::tcp::socket& socket) : socket(socket) {}

    constexpr static auto methods = ineffa::make_constexpr_map<std::string_view, uint8_t> ({
        "Unknown", "GET", "POST"
    });

    auto get_query(const std::string_view key) const noexcept -> std::string_view {
        if (key.empty())
            return "";

        size_t pos = 0;
        while (pos < querys.length()) {
            size_t eq_pos = querys.find('=', pos);
            if (eq_pos == std::string_view::npos)
                break;

            size_t amp_pos = querys.find('&', eq_pos);
            size_t end_pos = (amp_pos == std::string_view::npos) ? querys.length() : amp_pos;

            std::string_view current_key = querys.substr(pos, eq_pos - pos);
            if (current_key == key)
                return querys.substr(eq_pos + 1, end_pos - eq_pos - 1);

            pos = end_pos + 1;
        }

        return "";
    }

    auto get_header(const std::string_view key) const noexcept -> std::string_view {
        if (size_t pos = headers.find(key); pos != std::string_view::npos) {
            size_t val_start = pos + key.length() + 1;
            while (val_start < headers.length() && headers[val_start] == ' ') 
                val_start++;
            
            if (size_t val_end = headers.find("\r\n", val_start); val_end != std::string_view::npos)
                return headers.substr(val_start, val_end - val_start);
        }
        return "";
    }

    auto read_body() const -> awaitable<std::vector<char>> {
        std::vector<char> body;
        
        std::string_view content_length_str = get_header("Content-Length");
        if (content_length_str.empty()) 
            co_return body;

        size_t content_length = 0;
        std::from_chars(content_length_str.data(), content_length_str.data() + content_length_str.size(), content_length);

        if (content_length == 0) 
            co_return body;

        body.reserve(content_length);
        const char* buf_start = buffer.data();
        size_t existing_body_size = std::min(buffer.size() - header_size, content_length);

        if (existing_body_size > 0)
            body.append_range(std::span(buf_start + header_size, existing_body_size));

        if (body.size() < content_length) {
            size_t remaining = content_length - body.size();
            body.resize(content_length);
            co_await net::async_read(
                socket, 
                net::buffer(body.data() + existing_body_size, remaining), 
                use_awaitable
            );
        }

        co_return body;
    }

    friend server_t;
};

struct response_t {
    std::string headers;
private:
    net::ip::tcp::socket& socket;
public:
    int status_code = 200;
    
    explicit response_t(net::ip::tcp::socket& socket) : socket(socket) {}

    template <typename T>
    void set(const std::string_view key, T&& value) {
        std::format_to(std::back_inserter(headers), "{}: {}\r\n", key, std::forward<T>(value));
    }

    auto send_header() const -> awaitable<void> {
        std::string header_data;
        header_data.reserve(64);

        std::format_to(std::back_inserter(header_data), 
            "HTTP/1.1 {} {}\r\n"
            "{}\r\n",
            status_code, status_texts(status_code).value_or("Unkonwn"),
            headers
        );

        co_await net::async_write(socket, net::buffer(header_data), use_awaitable);
    }

    auto send_data(const std::span<const char> data) const -> awaitable<void> {
        if (!data.empty())
            co_await net::async_write(socket, data, use_awaitable);
        co_return;
    }

    auto send(const std::span<const char> data, std::string_view content_type = "text/plain") -> awaitable<void> {
        set("Content-Length", data.size());
        set("Content-Type", content_type);
        co_await send_header();
        co_await send_data(data);
        co_return;
    }

    friend server_t;
};

using route_handler_t = std::function<awaitable<void>(const request_t&, response_t&)>;

class server_t {
public:
    server_t(net::io_context& io_context): io_context_(io_context) {}

    void get(const std::string_view path, route_handler_t handler) {
        get_routes_[path] = std::move(handler);
    }

    void post(const std::string_view path, route_handler_t handler) {
        post_routes_[path] = std::move(handler);
    }

    void static_dir(std::filesystem::path path) {
        static_dir_ = path;
    }

    void listen(const std::string_view host, uint16_t port) {
        std::error_code ec;
        
        net::ip::address addr = net::ip::make_address(host, ec);
        if (ec) [[unlikely]]
            throw std::runtime_error(std::format("falid to make address of {}, error code: {}", host, ec.value()));

        auto endpoint = net::ip::tcp::endpoint(addr, port);
        auto acceptor = net::ip::tcp::acceptor(io_context_);

        acceptor.open(endpoint.protocol());
        acceptor.set_option(net::socket_base::reuse_address(true));

        while (true) {
            if(!acceptor.bind(endpoint, ec))
                break;
            
            if (ec == net::error::address_in_use || ec == net::error::access_denied)
                endpoint.port(endpoint.port() + 1);
            else throw std::runtime_error(std::format("falid to bind port to host '{}', error code: {}", host, ec.value()));
        }
        acceptor.listen();
        this->port = endpoint.port();
        
        net::co_spawn(io_context_, [](server_t& server, net::ip::tcp::acceptor acceptor) -> awaitable<void> {
            auto executor = co_await net::this_coro::executor;

            while (true) {
                net::ip::tcp::socket socket = co_await acceptor.async_accept(use_awaitable);
                net::co_spawn(executor, server.handle_session(std::move(socket)), net::detached);
            }
        }(*this, std::move(acceptor)), net::detached);
    }

private:
    net::io_context& io_context_;
    std::filesystem::path static_dir_;
    ineffa::flat_hash_map<std::string, route_handler_t> get_routes_;
    ineffa::flat_hash_map<std::string, route_handler_t> post_routes_;
public:
    std::function<void(const std::exception&)> on_session_error = [](const std::exception&){};
    std::function<void(request_t&)> on_request = [](request_t&){};
    uint16_t port;

private:
    auto decode_url(char* str_data, size_t len) -> std::string_view {
        size_t write_idx = 0;

        for (size_t i = 0; i < len; ++i) {
            if (str_data[i] == '%' && i + 2 < len) {

                auto hex_to_int = [](char c) -> int {
                    if (c >= '0' && c <= '9') return c - '0';
                    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                    return 0;
                };

                str_data[write_idx++] = (hex_to_int(str_data[i + 1]) << 4) | hex_to_int(str_data[i + 2]);
                i += 2;
            } 

            else if (str_data[i] == '+')
                str_data[write_idx++] = ' ';
            else
                str_data[write_idx++] = str_data[i];
        }

        return std::string_view(str_data, write_idx);
    }

    auto parse_request(net::ip::tcp::socket& socket) -> awaitable<request_t> {
        auto req = request_t(socket);
        req.header_size = co_await net::async_read_until(socket, net::dynamic_buffer(req.buffer), "\r\n\r\n", use_awaitable);

        auto header = std::string_view(req.buffer.data(), req.header_size);

        if (size_t line_end = header.find("\r\n"); line_end != std::string_view::npos) {
            std::string_view line = header.substr(0, line_end);
            
            size_t method_end = line.find(' ');
            size_t path_end = line.find(' ', method_end + 1);

            if (method_end != std::string_view::npos && path_end != std::string_view::npos) {
                std::string_view method_str = line.substr(0, method_end);

                req.method = req.methods(method_str).value_or(req.methods["Unknown"]);

                req.path = decode_url(const_cast<char*>(line.data()) + method_end + 1, path_end - method_end - 1);
                
                if (size_t query_pos = req.path.find('?'); query_pos != std::string_view::npos) {
                    req.querys = req.path.substr(query_pos + 1);
                    req.path = req.path.substr(0, query_pos);
                }

                req.version = line.substr(path_end + 1);
            }

            req.headers = header.substr(line_end + 2);
        }

        co_return req;
    }

    auto inline send_file(response_t& res, std::filesystem::path file_path) -> awaitable<void> {
        std::error_code ec;
        size_t file_size = std::filesystem::file_size(file_path, ec);
                        
        res.set("Content-Type", mime_types(file_path.extension().string()).value_or("application/octet-stream"));
        res.set("Content-Length", file_size);
        co_await res.send_header();

        auto executor = co_await net::this_coro::executor;
        auto file = net::stream_file(executor, file_path.string(), net::stream_file::read_only);

        constexpr size_t chunk_buffer_size = 65536;
        auto chunk_buffer = std::make_unique<char[]>(chunk_buffer_size);
                
        while (true) {
            size_t bytes_read = co_await file.async_read_some(
                net::buffer(chunk_buffer.get(), chunk_buffer_size), 
                net::redirect_error(use_awaitable, ec)
            );

            if (ec == net::error::eof || bytes_read == 0)
                break;

            if (ec)
                throw std::system_error(ec);

            co_await res.send_data(std::span(chunk_buffer.get(), chunk_buffer.get() + bytes_read));
        }

        co_return;
    }

    auto handle_session(net::ip::tcp::socket socket) -> awaitable<void> {
        try {
            request_t req = co_await parse_request(socket);
            on_request(req);

            auto res = response_t(socket);

            switch (req.method) {
                case req.methods["GET"]: {
                    if (auto get_it = get_routes_.find(req.path); get_it != get_routes_.end()) {
                        co_await get_it->second(req, res);
                        goto end;
                    }

                    if (static_dir_.empty())
                        goto reponse_404;
            

                    std::string_view rel_str = (req.path == "/") ? "index.html" : req.path.substr(1);
                    std::u8string_view u8_rel_str(
                        reinterpret_cast<const char8_t*>(rel_str.data()), 
                        rel_str.size()
                    );

                    std::filesystem::path file_path = static_dir_ / u8_rel_str;

                    if (std::error_code ec; !std::filesystem::is_regular_file(file_path, ec))
                        goto reponse_404;

                    co_await send_file(res, std::move(file_path));
                    goto end;
                }

                case req.methods["POST"]: {
                    if (auto post_it = post_routes_.find(req.path); post_it != post_routes_.end()) {
                        co_await post_it->second(req, res);
                        goto end;
                    }
                    break;
                }
                
                case req.methods["Unknown"]: {
                    goto reponse_404;
                }

                default: std::unreachable();
            }

        reponse_404:
            res.status_code = 404;
            co_await res.send(status_texts[404]);
        }
        catch(const std::exception& e) {
            on_session_error(e);
        }
        
    end:
        std::error_code ec;
        ec = socket.shutdown(net::ip::tcp::socket::shutdown_send, ec);
        ec = socket.close(ec);
        co_return;
    } 
    
};

}