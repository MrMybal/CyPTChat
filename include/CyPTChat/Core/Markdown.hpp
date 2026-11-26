#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <map>

namespace cyptchat {
enum class MarkdownKind {
    Document,
    Paragraph,
    Text,
    Mention,
    ChannelMention,
    CodeBlock,
    InlineCode,
    Quote,
    Attachment,
    Heading,
    UnorderedList,
    OrderedList,
    ListItem,
    ThematicBreak,
    Emphasis,
    Strong,
    Strikethrough,
    Link,
    Image,
    HardBreak,
    SoftBreak,
    Table,
    TableHead,
    TableBody,
    TableRow,
    TableCell
};
/// UI-neutral CommonMark/GFM AST. Renderers must escape text and never inject it as HTML.
struct MarkdownNode {
    MarkdownKind kind{MarkdownKind::Document};
    std::string text, info;
    std::vector<MarkdownNode> children;
    std::map<std::string, std::string> attributes;
};
/// CommonMark/GFM AST with chat mentions and attachment references. Raw HTML is plain text.
/// Unsafe URL schemes are removed. Text/attributes still require escaping in a host HTML renderer.
[[nodiscard]] MarkdownNode parseMarkdown(std::string_view source);
} // namespace cyptchat
