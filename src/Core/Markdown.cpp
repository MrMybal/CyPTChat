#include <CyPTChat/Core/Markdown.hpp>
#include <md4c/md4c.h>
extern "C" {
#include <md4c/entity.h>
}
#include <algorithm>
#include <charconv>
#include <cctype>
#include <exception>
#include <stdexcept>

namespace cyptchat {
namespace {
std::string utf8(unsigned code) {
    if (code == 0 || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))
        code = 0xfffd;
    std::string text;
    if (code < 0x80)
        text += static_cast<char>(code);
    else if (code < 0x800) {
        text += static_cast<char>(0xc0 | (code >> 6));
        text += static_cast<char>(0x80 | (code & 63));
    } else if (code < 0x10000) {
        text += static_cast<char>(0xe0 | (code >> 12));
        text += static_cast<char>(0x80 | ((code >> 6) & 63));
        text += static_cast<char>(0x80 | (code & 63));
    } else {
        text += static_cast<char>(0xf0 | (code >> 18));
        text += static_cast<char>(0x80 | ((code >> 12) & 63));
        text += static_cast<char>(0x80 | ((code >> 6) & 63));
        text += static_cast<char>(0x80 | (code & 63));
    }
    return text;
}
std::string entity(std::string_view source) {
    if (source.size() > 3 && source[0] == '&' && source[1] == '#') {
        auto digits = source.substr(2, source.size() - 3);
        int base = 10;
        if (digits.starts_with('x') || digits.starts_with('X')) {
            digits.remove_prefix(1);
            base = 16;
        }
        unsigned value = 0;
        auto result = std::from_chars(digits.data(), digits.data() + digits.size(), value, base);
        return result.ec == std::errc{} ? utf8(value) : utf8(0xfffd);
    }
    if (const auto* found = entity_lookup(source.data(), source.size())) {
        auto out = utf8(found->codepoints[0]);
        if (found->codepoints[1])
            out += utf8(found->codepoints[1]);
        return out;
    }
    return std::string(source);
}
std::string attribute(const MD_ATTRIBUTE& value) {
    if (!value.size)
        return {};
    std::string result;
    for (unsigned i = 0; value.substr_offsets[i] < value.size; ++i) {
        const auto start = value.substr_offsets[i], end = value.substr_offsets[i + 1];
        const auto part = std::string_view(value.text + start, end - start);
        if (value.substr_types[i] == MD_TEXT_ENTITY)
            result += entity(part);
        else if (value.substr_types[i] == MD_TEXT_NULLCHAR)
            result += utf8(0xfffd);
        else
            result += part;
    }
    return result;
}
std::string safeUrl(std::string value) {
    std::string compact;
    for (const auto c : value)
        if (static_cast<unsigned char>(c) > 32 && c != 127)
            compact += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (compact.starts_with("//") || compact.starts_with('\\'))
        return {};
    const auto colon = compact.find(':');
    const auto slash = compact.find('/');
    if (colon != std::string::npos && (slash == std::string::npos || colon < slash)) {
        const auto scheme = compact.substr(0, colon);
        if (scheme != "http" && scheme != "https" && scheme != "mailto" && scheme != "attachment")
            return {};
    }
    return value;
}
bool identifier(char c) {
    const auto v = static_cast<unsigned char>(c);
    return v >= 128 || std::isalnum(v) != 0 || c == '_' || c == '-' || c == '.';
}
struct Parser {
    MarkdownNode root;
    std::vector<MarkdownNode*> stack{&root};
    std::exception_ptr error;
    std::size_t nodes{};
    template <class F> int guard(F work) noexcept {
        try {
            work();
            return 0;
        } catch (...) {
            error = std::current_exception();
            return 1;
        }
    }
    MarkdownNode& push(MarkdownKind kind) {
        if (stack.size() > 128 || ++nodes > 100000)
            throw std::length_error("Markdown AST complexity limit");
        auto& children = stack.back()->children;
        children.push_back({});
        children.back().kind = kind;
        stack.push_back(&children.back());
        return children.back();
    }
    void text(std::string_view input, bool mentions = true) {
        auto& children = stack.back()->children;
        auto append = [&](std::string_view value) {
            if (value.empty())
                return;
            if (children.empty() || children.back().kind != MarkdownKind::Text) {
                MarkdownNode node;
                node.kind = MarkdownKind::Text;
                children.push_back(std::move(node));
            }
            children.back().text += value;
        };
        if (!mentions) {
            append(input);
            return;
        }
        for (std::size_t i = 0; i < input.size();) {
            const bool boundary = i == 0 || !identifier(input[i - 1]);
            if (boundary && (input[i] == '@' || input[i] == '#') && i + 1 < input.size() &&
                identifier(input[i + 1])) {
                auto end = i + 1;
                while (end < input.size() && identifier(input[end]))
                    ++end;
                auto& node = push(input[i] == '@' ? MarkdownKind::Mention : MarkdownKind::ChannelMention);
                node.text = std::string(input.substr(i + 1, end - i - 1));
                stack.pop_back();
                i = end;
                continue;
            }
            if (input.substr(i).starts_with("attachment://")) {
                auto end = i + 13;
                while (end < input.size() && identifier(input[end]))
                    ++end;
                if (end > i + 13) {
                    auto& node = push(MarkdownKind::Attachment);
                    node.text = std::string(input.substr(i + 13, end - i - 13));
                    stack.pop_back();
                    i = end;
                    continue;
                }
            }
            append(input.substr(i++, 1));
        }
    }
};
} // namespace
MarkdownNode parseMarkdown(std::string_view source) {
    if (source.size() > 1024 * 1024)
        throw std::length_error("Markdown source limit");
    Parser state;
    MD_PARSER parser{};
    parser.flags = MD_DIALECT_GITHUB | MD_FLAG_NOHTML;
    parser.enter_block = [](MD_BLOCKTYPE type, void* detail, void* data) {
        auto& p = *static_cast<Parser*>(data);
        return p.guard([&] {
            if (type == MD_BLOCK_DOC)
                return;
            MarkdownKind kind = MarkdownKind::Paragraph;
            switch (type) {
            case MD_BLOCK_QUOTE:
                kind = MarkdownKind::Quote;
                break;
            case MD_BLOCK_UL:
                kind = MarkdownKind::UnorderedList;
                break;
            case MD_BLOCK_OL:
                kind = MarkdownKind::OrderedList;
                break;
            case MD_BLOCK_LI:
                kind = MarkdownKind::ListItem;
                break;
            case MD_BLOCK_HR:
                kind = MarkdownKind::ThematicBreak;
                break;
            case MD_BLOCK_H:
                kind = MarkdownKind::Heading;
                break;
            case MD_BLOCK_CODE:
                kind = MarkdownKind::CodeBlock;
                break;
            case MD_BLOCK_TABLE:
                kind = MarkdownKind::Table;
                break;
            case MD_BLOCK_THEAD:
                kind = MarkdownKind::TableHead;
                break;
            case MD_BLOCK_TBODY:
                kind = MarkdownKind::TableBody;
                break;
            case MD_BLOCK_TR:
                kind = MarkdownKind::TableRow;
                break;
            case MD_BLOCK_TH:
            case MD_BLOCK_TD:
                kind = MarkdownKind::TableCell;
                break;
            default:
                break;
            }
            auto& node = p.push(kind);
            if (type == MD_BLOCK_CODE)
                node.info = attribute(static_cast<MD_BLOCK_CODE_DETAIL*>(detail)->info);
            if (type == MD_BLOCK_H)
                node.attributes["level"] = std::to_string(static_cast<MD_BLOCK_H_DETAIL*>(detail)->level);
            if (type == MD_BLOCK_OL)
                node.attributes["start"] = std::to_string(static_cast<MD_BLOCK_OL_DETAIL*>(detail)->start);
            if (type == MD_BLOCK_LI) {
                const auto* item = static_cast<MD_BLOCK_LI_DETAIL*>(detail);
                if (item->is_task)
                    node.attributes["checked"] = item->task_mark == ' ' ? "false" : "true";
            }
            if (type == MD_BLOCK_TH || type == MD_BLOCK_TD)
                node.attributes["align"] =
                    std::to_string(static_cast<unsigned>(static_cast<MD_BLOCK_TD_DETAIL*>(detail)->align));
        });
    };
    parser.leave_block = [](MD_BLOCKTYPE type, void*, void* data) {
        auto& p = *static_cast<Parser*>(data);
        return p.guard([&] {
            if (type != MD_BLOCK_DOC)
                p.stack.pop_back();
        });
    };
    parser.enter_span = [](MD_SPANTYPE type, void* detail, void* data) {
        auto& p = *static_cast<Parser*>(data);
        return p.guard([&] {
            MarkdownKind kind = MarkdownKind::Emphasis;
            switch (type) {
            case MD_SPAN_STRONG:
                kind = MarkdownKind::Strong;
                break;
            case MD_SPAN_DEL:
                kind = MarkdownKind::Strikethrough;
                break;
            case MD_SPAN_CODE:
                kind = MarkdownKind::InlineCode;
                break;
            case MD_SPAN_A:
                kind = MarkdownKind::Link;
                break;
            case MD_SPAN_IMG:
                kind = MarkdownKind::Image;
                break;
            default:
                break;
            }
            auto& node = p.push(kind);
            if (type == MD_SPAN_A) {
                const auto* link = static_cast<MD_SPAN_A_DETAIL*>(detail);
                node.info = safeUrl(attribute(link->href));
                node.attributes["title"] = attribute(link->title);
            }
            if (type == MD_SPAN_IMG) {
                const auto* image = static_cast<MD_SPAN_IMG_DETAIL*>(detail);
                node.info = safeUrl(attribute(image->src));
                node.attributes["title"] = attribute(image->title);
            }
        });
    };
    parser.leave_span = [](MD_SPANTYPE, void*, void* data) {
        auto& p = *static_cast<Parser*>(data);
        return p.guard([&] { p.stack.pop_back(); });
    };
    parser.text = [](MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* data) {
        auto& p = *static_cast<Parser*>(data);
        return p.guard([&] {
            if (type == MD_TEXT_CODE) {
                p.stack.back()->text.append(text, size);
                return;
            }
            if (type == MD_TEXT_BR || type == MD_TEXT_SOFTBR) {
                p.push(type == MD_TEXT_BR ? MarkdownKind::HardBreak : MarkdownKind::SoftBreak);
                p.stack.pop_back();
                return;
            }
            if (type == MD_TEXT_ENTITY) {
                p.text(entity({text, size}), false);
                return;
            }
            if (type == MD_TEXT_NULLCHAR) {
                p.text(utf8(0xfffd), false);
                return;
            }
            p.text({text, size});
        });
    };
    const auto result = md_parse(source.data(), static_cast<MD_SIZE>(source.size()), &parser, &state);
    if (state.error)
        std::rethrow_exception(state.error);
    if (result != 0)
        throw std::runtime_error("Markdown parser failed");
    return std::move(state.root);
}
} // namespace cyptchat
