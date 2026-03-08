module;

#include <bit>
#include <span>
#include <filesystem>
#include <fstream>
#include <expected>
#include <memory>

export module ineffa.bmp_image;

export namespace ineffa::bmp_image {
    enum class pixel_format_t : uint8_t {
        Unknown,
        Gray8,
        RGB24,
        BGR24,
        RGBA32,
        BGRA32
    };

    constexpr auto get_channels(pixel_format_t fmt) noexcept -> int32_t {
        switch (fmt) {
            case pixel_format_t::Gray8:  return 1;
            case pixel_format_t::RGB24:
            case pixel_format_t::BGR24:  return 3;
            case pixel_format_t::RGBA32:
            case pixel_format_t::BGRA32: return 4;
            default: return 0;
        }
    }

    struct bmp_info_header_t {
        uint32_t size = 40;
        int32_t  width;
        int32_t  height;
        uint16_t planes = 1;
        uint16_t bit_count;
        uint32_t compression;
        uint32_t size_image;
        int32_t  x_pixels_per_meter;
        int32_t  y_pixels_per_meter;
        uint32_t colors_used;
        uint32_t colors_important;
    };

    static_assert(sizeof(bmp_info_header_t) == 40 && std::endian::native == std::endian::little);

    class image_view_t {
    protected:
        uint8_t* data_ = nullptr;
    public:
        int32_t width;
        int32_t height;
        pixel_format_t pixel_format;

        image_view_t(uint8_t* data, int32_t width, int32_t height, pixel_format_t pixel_format):
            data_(data),
            width(width),
            height(height),
            pixel_format(pixel_format)
        {}

        bool empty() const noexcept {
            return data_ == nullptr;
        }

        auto data() const& noexcept -> uint8_t* {
            return data_;
        }

        auto channels() const noexcept -> int32_t {
            return get_channels(pixel_format);
        }

        auto row_stride() const noexcept -> int64_t {
            return ((int64_t)width * channels() + 3) & ~int64_t(3);
        }

        auto size() const noexcept -> int64_t {
            return (int64_t)width * height * get_channels(pixel_format);
        }

        auto bmp_image_size() const noexcept -> int64_t {
            constexpr int64_t file_header_size = 14;
            size_t palette_size = channels() == 1 ? 1024 : 0;
            return file_header_size + sizeof(bmp_info_header_t) + palette_size + row_stride() * height;
        }

        auto sub_view(int32_t row_start, int32_t rows) const noexcept -> image_view_t {
            return image_view_t(data_ + row_start * width * channels(), width, rows, pixel_format);
        }

        bool save_to(uint8_t* dest) noexcept {
            if (!dest || !data_ || width == 0 || height == 0 || pixel_format == pixel_format_t::Unknown)
                return false;

            const int32_t channels = get_channels(pixel_format);
            const size_t row_stride = this->row_stride();
            const size_t data_size = row_stride * height;

            const int32_t file_header_size = 14;
            const int32_t info_header_size = sizeof(bmp_info_header_t);
            const int32_t palette_size = channels == 1 ? 1024 : 0;
            const int64_t file_size = file_header_size + info_header_size + palette_size + data_size;
            const int32_t offset_size = file_header_size + info_header_size + palette_size;

            uint16_t file_header[7] = {
                0x4D42,
                uint16_t(file_size & 0xffff),
                uint16_t(file_size >> 16),
                0,
                0,
                uint16_t(offset_size & 0xffff),
                uint16_t(offset_size >> 16),
            };

            bmp_info_header_t info_header = {};
            info_header.width = width;
            info_header.height = -height;
            info_header.bit_count = channels * 8;
            info_header.size_image = data_size;

            std::memcpy(dest, &file_header, sizeof(file_header)); 
            dest += sizeof(file_header);

            std::memcpy(dest, &info_header, sizeof(info_header)); 
            dest += sizeof(info_header);

            if (channels == 1) {
                std::unique_ptr<uint32_t[]> palette = std::make_unique<uint32_t[]>(256);
                for (uint32_t i = 0; i < 256; ++i)
                    palette[i] = i | (i << 8) | (i << 16) | (255u << 24);
                
                std::memcpy(dest, (uint8_t*)palette.get(), 1024); 
                dest += 1024;
            }

            auto write_pixels = [&]<pixel_format_t pixel_format>() {
                constexpr int32_t channels = get_channels(pixel_format);

                for (int32_t y = 0; y < height; ++y) {
                    uint8_t* __restrict src_row = data_ + y * width * channels;
                    uint8_t* __restrict dest_row = dest + y * row_stride;

                    for (int32_t x = 0; x < width; ++x) {
                        if constexpr (pixel_format == pixel_format_t::BGR24)
                            std::memcpy(src_row, dest_row, 3);

                        else if constexpr (pixel_format == pixel_format_t::BGRA32)
                            *(uint32_t*)std::assume_aligned<4>(dest_row) = *(uint32_t*)std::assume_aligned<4>(src_row);

                        else if constexpr (pixel_format == pixel_format_t::Gray8)
                            *dest_row = *src_row;

                        else if constexpr (pixel_format == pixel_format_t::RGB24) {
                            dest_row[0] = src_row[2];
                            dest_row[1] = src_row[1];
                            dest_row[2] = src_row[0];
                        }

                        else if constexpr (pixel_format == pixel_format_t::RGBA32) {
                            dest_row[0] = src_row[2];
                            dest_row[1] = src_row[1];
                            dest_row[2] = src_row[0];
                            dest_row[3] = src_row[3];
                        } 
                        
                        src_row += channels;
                        dest_row += channels;
                    }
                }
            };

            switch (pixel_format) {
                case pixel_format_t::RGB24:  write_pixels.template operator()<pixel_format_t::RGB24>(); break;
                case pixel_format_t::BGR24:  write_pixels.template operator()<pixel_format_t::BGR24>(); break;
                case pixel_format_t::RGBA32: write_pixels.template operator()<pixel_format_t::RGBA32>(); break;
                case pixel_format_t::BGRA32: write_pixels.template operator()<pixel_format_t::BGRA32>(); break;
                case pixel_format_t::Gray8:  write_pixels.template operator()<pixel_format_t::Gray8>(); break;
                default: return false;
            }

            return true;
        }
    };

    class image_t : public image_view_t {
    public:
        image_t() : image_view_t(nullptr, 0, 0, {}) {};

        image_t(int32_t width, int32_t height, pixel_format_t pixel_format):
            image_view_t(new uint8_t[width * height * get_channels(pixel_format)], width, height, pixel_format)
        {}

        ~image_t() {
            delete[] data_;
        }

        image_t(image_t&& other) noexcept : image_view_t(other.data_, other.width, other.height, other.pixel_format) {
            other.data_ = nullptr;
            other.width = 0;
            other.height = 0;
            other.pixel_format = pixel_format_t::Unknown;
        }

        auto operator=(image_t&& other) noexcept -> image_t& {
            if (this != &other) [[likely]] {
                delete[] data_;
                data_ = std::exchange(other.data_, nullptr);
                width = std::exchange(other.width, 0);
                height = std::exchange(other.height, 0);
                pixel_format = std::exchange(other.pixel_format, pixel_format_t::Unknown);
            }
            return *this;
        }

        image_t(const image_t&) = delete;
        image_t& operator=(const image_t&) = delete;

    };

    template <pixel_format_t convert_to = pixel_format_t::RGBA32>
    requires (convert_to != pixel_format_t::Unknown)
    [[nodiscard]] auto load(int32_t width, int32_t height, pixel_format_t fmt, std::span<const uint8_t> data) -> image_t {
        const int32_t input_channels = get_channels(fmt);
        const int32_t target_channels = get_channels(convert_to);
        const int64_t row_stride = ((int64_t)width * input_channels + 3) & ~int64_t(3);

        image_t result = image_t(width, height, convert_to);

        auto read_pixels = [&]<pixel_format_t pixel_format>() {
            constexpr int32_t channels = get_channels(pixel_format);

            struct color_rgba_t { uint8_t r, g, b, a; };

            auto decode_pixel = [](const uint8_t* src) -> color_rgba_t {
                uint8_t r, g, b, a;

                if constexpr (pixel_format == pixel_format_t::RGBA32 || pixel_format == pixel_format_t::RGB24) {
                    r = src[0];
                    g = (channels >= 2) ? src[1] : r;
                    b = (channels >= 3) ? src[2] : r;
                    a = (channels == 4) ? src[3] : 255;
                } 
                else {
                    b = src[0];
                    g = (channels >= 2) ? src[1] : b;
                    r = (channels >= 3) ? src[2] : b;
                    a = (channels == 4) ? src[3] : 255;
                }

                return color_rgba_t { r, g, b, a };
            };

            auto encode_pixel = [](uint8_t* dest, color_rgba_t pixel) {
                if constexpr (convert_to == pixel_format_t::Gray8) {
                    dest[0] = static_cast<uint8_t>((19595 * pixel.r + 38469 * pixel.g + 7472 * pixel.b) >> 16);
                } else if constexpr (convert_to == pixel_format_t::RGB24) {
                    dest[0] = pixel.r; dest[1] = pixel.g; dest[2] = pixel.b;
                } else if constexpr (convert_to == pixel_format_t::BGR24) {
                    dest[0] = pixel.b; dest[1] = pixel.g; dest[2] = pixel.r;
                } else if constexpr (convert_to == pixel_format_t::RGBA32) {
                    std::memcpy(dest, &pixel, 4);
                } else if constexpr (convert_to == pixel_format_t::BGRA32) {
                    dest[0] = pixel.b; dest[1] = pixel.g; dest[2] = pixel.r; dest[3] = pixel.a;
                }
            };

            for (int32_t y = 0; y < height; y++) {
                const uint8_t* __restrict src_row = data.data() + row_stride * y;
                uint8_t* __restrict dst_row = result.data() + (size_t)y * width * target_channels;

                for (int32_t x = 0; x < width; ++x) {
                    color_rgba_t pixel = decode_pixel(src_row + x * channels);
                    encode_pixel(dst_row + x * target_channels, pixel);
                }
            }
        };

        switch (fmt) {
            case pixel_format_t::RGB24:  read_pixels.template operator()<pixel_format_t::RGB24>(); break;
            case pixel_format_t::BGR24:  read_pixels.template operator()<pixel_format_t::BGR24>(); break;
            case pixel_format_t::RGBA32: read_pixels.template operator()<pixel_format_t::RGBA32>(); break;
            case pixel_format_t::BGRA32: read_pixels.template operator()<pixel_format_t::BGRA32>(); break;
            case pixel_format_t::Gray8:  read_pixels.template operator()<pixel_format_t::Gray8>(); break;
            default: return image_t();
        }

        return result;
    }

     template <pixel_format_t convert_to = pixel_format_t::RGBA32>
    requires (convert_to != pixel_format_t::Unknown)
    [[nodiscard]] auto load(const std::filesystem::path& path) -> std::expected<image_t, std::string_view> {
        std::ifstream file(path, std::ios::binary);
        if (!file)
            return std::unexpected("file not found");

        uint16_t file_header[7];
        if (!file.read((char*)file_header, sizeof(file_header)))
            return std::unexpected("can not read file header");

        uint16_t file_type = file_header[0];
        uint32_t offset_size = file_header[5] | file_header[6] << 16;

        if (file_type != 0x4D42)
            return std::unexpected("invalid bmp file header");

        bmp_info_header_t info_header;
        if (!file.read((char*)&info_header, sizeof(info_header)))
            return std::unexpected("can not read file info");

        if (info_header.compression != 0 && info_header.compression != 3)
            return std::unexpected("unsupported bmp format");

        int32_t width = info_header.width;
        int32_t height = info_header.height;
        bool is_top_to_down = height < 0;
        height = std::abs(height);

        if (width <= 0 || height == 0) 
            return std::unexpected("invalid bmp file header");

        file.seekg(offset_size, std::ios::beg);
        if (file.fail())
             return std::unexpected("can not read file");

        size_t total_pixels = (size_t)width * height;
        uint8_t input_channels = info_header.bit_count / 8;
        uint8_t target_channels = get_channels(convert_to);
        size_t row_stride = (width * input_channels + 3) & ~3;
        
        if (!(input_channels == 1 || input_channels == 3 || input_channels == 4))
            return std::unexpected("unsupported bmp format");

        image_t result = image_t(width, height, convert_to);

        auto read_pixels = [&]<int channels>() -> std::string_view {
            struct color_rgba_t { uint8_t r, g, b, a; };

            std::unique_ptr<uint8_t[]> row_buffer = std::make_unique<uint8_t[]>(row_stride);
            std::span<uint8_t> dst_span(result.data(), total_pixels * target_channels);

            auto decode_pixel = [](uint8_t* src) -> color_rgba_t {
                uint8_t b = src[0];
                uint8_t g = (channels >= 2) ? src[1] : src[0];
                uint8_t r = (channels >= 3) ? src[2] : src[0];
                uint8_t a = (channels == 4) ? src[3] : 255;
                
                if constexpr (channels == 1) return { b, b, b, 255 };
                if constexpr (channels == 3) return { r, g, b, 255 };
                if constexpr (channels == 4) return { r, g, b, a };
                else return { 0, 0, 0, 255 };
            };

            auto encode_pixel = [](uint8_t* dest, color_rgba_t pixel) {
                if constexpr (convert_to == pixel_format_t::Gray8) {
                    dest[0] = static_cast<uint8_t>((19595 * pixel.r + 38469 * pixel.g + 7472 * pixel.b) >> 16);
                } else if constexpr (convert_to == pixel_format_t::RGB24) {
                    dest[0] = pixel.r; dest[1] = pixel.g; dest[2] = pixel.b;
                } else if constexpr (convert_to == pixel_format_t::BGR24) {
                    dest[0] = pixel.b; dest[1] = pixel.g; dest[2] = pixel.r;
                } else if constexpr (convert_to == pixel_format_t::RGBA32) {
                    std::memcpy(dest, &pixel, 4);
                } else if constexpr (convert_to == pixel_format_t::BGRA32) {
                    dest[0] = pixel.b; dest[1] = pixel.g; dest[2] = pixel.r; dest[3] = pixel.a;
                }
            };

            for (int32_t y = 0; y < height; y++) {
                if (!file.read((char*)row_buffer.get(), row_stride))
                    return "can not read file";

                int32_t dst_y = is_top_to_down ? y : (height - 1 - y);
                uint8_t* src_row = row_buffer.get();
                uint8_t* dst_row = dst_span.data() + (size_t)dst_y * width * target_channels;

                for (int32_t x = 0; x < width; ++x) {
                    color_rgba_t pixel = decode_pixel(src_row + x * channels);
                    encode_pixel(dst_row + x * target_channels, pixel);
                }
            }
            return "";
        };

        std::string_view err = [&] {
            switch (input_channels) {
                case 1: return read_pixels.template operator()<1>();
                case 3: return read_pixels.template operator()<3>();
                case 4: return read_pixels.template operator()<4>();
                default: return "unsupported bmp format";
            }
        }();

        if (!err.empty())
            return std::unexpected(err);

        return result;
    }
}