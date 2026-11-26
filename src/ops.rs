// Every text operation Rinse offers. All are pure functions of (text, options) so
// the UI, custom tasks and the `rinse clip` command share exactly the same behavior.

use regex::Regex;
use serde::Serialize;
use serde_json::Value;
use std::collections::HashSet;
use std::sync::LazyLock;
use unicode_segmentation::UnicodeSegmentation;

#[derive(Serialize, Clone, Copy)]
pub struct OpInfo {
    pub id: &'static str,
    pub group: &'static str,
    pub label: &'static str,
    pub hint: &'static str,
}

const fn op(id: &'static str, group: &'static str, label: &'static str, hint: &'static str) -> OpInfo {
    OpInfo { id, group, label, hint }
}

/// The catalog the UI renders, in display order.
pub const CATALOG: &[OpInfo] = &[
    op("smart_clean", "Quick clean", "Smart Clean", "Hidden characters, quote bars, odd spaces, quotes (see Settings), trailing spaces, extra blank lines"),
    op("compact", "Quick clean", "Clean & Compact", "Smart Clean, then rejoin wrapped lines and drop blank lines"),
    op("remove_invisible", "Quick clean", "Remove hidden characters", "Zero-width spaces, BOM, soft hyphens, direction marks, control codes"),
    op("normalize_spaces", "Quick clean", "Normalize odd spaces", "Non-breaking and other Unicode spaces become plain spaces"),

    op("trim_lines", "Spaces & lines", "Trim lines", "Remove leading and trailing spaces on every line"),
    op("remove_extra_spaces", "Spaces & lines", "Remove extra spaces", "Collapse runs of spaces inside lines; keeps indentation"),
    op("remove_empty_lines", "Spaces & lines", "Remove empty lines", "Delete blank and whitespace-only lines"),
    op("collapse_blank_lines", "Spaces & lines", "Collapse blank lines", "At most one blank line between paragraphs"),
    op("join_paragraphs", "Spaces & lines", "Join wrapped lines", "Rejoin hard-wrapped lines; paragraphs and lists stay separate"),
    op("remove_line_breaks", "Spaces & lines", "All on one line", "Replace every line break with a space"),
    op("split_sentences", "Spaces & lines", "One sentence per line", "Split paragraphs into sentences"),
    op("spaces_to_returns", "Spaces & lines", "One word per line", "Replace spaces with line breaks"),
    op("single_to_double_returns", "Spaces & lines", "Single → double returns", "Put a blank line between every line"),
    op("double_to_single_returns", "Spaces & lines", "Double → single returns", "Remove the blank lines between lines"),
    op("fix_line_breaks", "Spaces & lines", "Fix line endings", "Windows/old-Mac line endings and Unicode separators become \\n"),
    op("tabs_to_spaces", "Spaces & lines", "Tabs → spaces", "Expand tabs to 4-column tab stops"),
    op("spaces_to_tabs", "Spaces & lines", "Spaces → tabs", "Leading groups of 4 spaces become tabs"),
    op("indent_more", "Spaces & lines", "Indent more", "Add 4 spaces to every line"),
    op("indent_less", "Spaces & lines", "Indent less", "Remove up to 4 spaces (or a tab) from every line"),

    op("quotes_straight", "Quotes & punctuation", "Straight quotes", "“ ” ‘ ’ « » → \" '"),
    op("quotes_curly", "Quotes & punctuation", "Curly quotes", "\" ' → “ ” ‘ ’ (apostrophes too)"),
    op("quotes_angle", "Quotes & punctuation", "Angle quotes", "Quotes → « » and ‹ ›"),
    op("quotes_chinese", "Quotes & punctuation", "Corner quotes", "Quotes → 「 」 and 『 』"),
    op("single_to_double", "Quotes & punctuation", "Single → double quotes", "Apostrophes inside words are left alone"),
    op("double_to_single", "Quotes & punctuation", "Double → single quotes", "\" → ' and “ ” → ‘ ’"),
    op("dots_to_ellipsis", "Quotes & punctuation", "... → …", "Three periods become an ellipsis"),
    op("ellipsis_to_dots", "Quotes & punctuation", "… → ...", "Ellipsis becomes three periods"),

    op("sentence_case", "Case", "Sentence case", "Capitalize the first letter of each sentence"),
    op("title_case", "Case", "Title Case", "Capitalize words; small words stay lowercase"),
    op("upper_case", "Case", "UPPERCASE", ""),
    op("lower_case", "Case", "lowercase", ""),
    op("random_case", "Case", "rAnDoM cAsE", ""),

    op("remove_duplicate_lines", "Remove", "Duplicate lines", "Keep the first copy of each line"),
    op("remove_duplicate_words", "Remove", "Repeated words", "\"the the\" → \"the\""),
    op("remove_line_numbers", "Remove", "Line numbers", "Strip \"1.\", \"2)\", \"3:\" at line starts"),
    op("remove_quote_prefix", "Remove", "Quote prefixes", "Strip email-style \"> \" at line starts"),
    op("remove_quote_bars", "Remove", "Quote bars │ ▌", "Strip the vertical bars terminals and chat apps put in front of quoted lines"),

    op("add_line_numbers", "Add", "Line numbers", "1. 2. 3. …"),
    op("add_quote_prefix", "Add", "Quote prefixes", "Start every line with \"> \""),

    op("sort_lines", "Sort & reverse", "Sort lines A → Z", "Natural order: 2 before 10"),
    op("sort_lines_reverse", "Sort & reverse", "Sort lines Z → A", ""),
    op("sort_words", "Sort & reverse", "Sort words in each line", ""),
    op("reverse_lines", "Sort & reverse", "Reverse line order", ""),
    op("reverse_text", "Sort & reverse", "Reverse text", "Backwards, character by character"),

    op("html_to_text", "Convert", "HTML → plain text", "Drop tags, scripts and styles; decode entities"),
    op("url_encode", "Convert", "URL encode", "Percent-encode for use in a link"),
    op("url_decode", "Convert", "URL decode", "%20 → space, and so on"),
    op("emoji_to_text", "Convert", "Emoji → words", "😀 → [grinning face]"),
    op("rot13", "Convert", "ROT13", ""),
    op("upside_down", "Convert", "uʍop ǝpısdn", "Upside-down text"),
    op("mirror", "Convert", "Mirror text", "Each line reversed, brackets flipped"),

    op("extract_links", "Extract", "Links", "Every web address, one per line"),
    op("extract_emails", "Extract", "Email addresses", ""),
    op("extract_phones", "Extract", "Phone numbers", ""),
    op("extract_unique_words", "Extract", "Unique words", "Each distinct word once, in order of appearance"),
];

pub fn apply(id: &str, text: &str, opts: &Value) -> Result<String, String> {
    let tab = opts.get("tab_width").and_then(Value::as_u64).unwrap_or(4).clamp(1, 16) as usize;
    Ok(match id {
        "smart_clean" => smart_clean_with(text, QuoteMode::from_opts(opts)),
        "compact" => compact(text, QuoteMode::from_opts(opts)),
        "remove_invisible" => remove_invisible(text),
        "normalize_spaces" => normalize_spaces(text),
        "trim_lines" => map_lines(text, |l| l.trim().to_string()),
        "remove_extra_spaces" => remove_extra_spaces(text),
        "remove_empty_lines" => remove_empty_lines(text),
        "collapse_blank_lines" => collapse_blank_lines(text),
        "join_paragraphs" => join_paragraphs(text),
        "remove_line_breaks" => remove_line_breaks(text),
        "split_sentences" => split_sentences(text),
        "spaces_to_returns" => spaces_to_returns(text),
        "single_to_double_returns" => single_to_double_returns(text),
        "double_to_single_returns" => remove_empty_lines(text),
        "fix_line_breaks" => fix_line_breaks(text),
        "tabs_to_spaces" => map_lines(text, |l| expand_tabs(l, tab)),
        "spaces_to_tabs" => map_lines(text, |l| spaces_to_tabs(l, tab)),
        "indent_more" => map_lines(text, |l| if l.trim().is_empty() { l.to_string() } else { format!("{}{l}", " ".repeat(tab)) }),
        "indent_less" => map_lines(text, |l| indent_less(l, tab)),
        "quotes_straight" => quotes_straight(text),
        "quotes_curly" => quotes_curly(text),
        "quotes_angle" => quotes_map(text, ['«', '»', '‹', '›']),
        "quotes_chinese" => quotes_map(text, ['「', '」', '『', '』']),
        "single_to_double" => single_to_double(text),
        "double_to_single" => text.replace('"', "'").replace('“', "‘").replace('”', "’"),
        "dots_to_ellipsis" => text.replace("...", "…"),
        "ellipsis_to_dots" => text.replace('…', "..."),
        "sentence_case" => sentence_case(text),
        "title_case" => title_case(text),
        "upper_case" => text.to_uppercase(),
        "lower_case" => text.to_lowercase(),
        "random_case" => random_case(text),
        "remove_duplicate_lines" => remove_duplicate_lines(text),
        "remove_duplicate_words" => remove_duplicate_words(text),
        "remove_line_numbers" => map_lines(text, |l| LINE_NUMBER.replace(l, "$1").into_owned()),
        "remove_quote_prefix" => map_lines(text, |l| QUOTE_PREFIX.replace(l, "$1").into_owned()),
        "remove_quote_bars" => remove_quote_bars(text),
        "add_line_numbers" => add_line_numbers(text),
        "add_quote_prefix" => map_lines(text, |l| if l.is_empty() { ">".into() } else { format!("> {l}") }),
        "sort_lines" => sort_lines(text, false),
        "sort_lines_reverse" => sort_lines(text, true),
        "sort_words" => map_lines(text, sort_words),
        "reverse_lines" => reverse_lines(text),
        "reverse_text" => text.graphemes(true).rev().collect(),
        "html_to_text" => html_to_text(text),
        "url_encode" => percent_encoding::utf8_percent_encode(text, URL_SET).to_string(),
        "url_decode" => percent_encoding::percent_decode_str(text).decode_utf8_lossy().into_owned(),
        "emoji_to_text" => emoji_to_text(text),
        "rot13" => text.chars().map(rot13).collect(),
        "upside_down" => upside_down(text),
        "mirror" => map_lines(text, mirror_line),
        "extract_links" => extract(text, &LINK, 0, trim_link),
        "extract_emails" => extract(text, &EMAIL, 0, |s| s.trim_end_matches('.').to_string()),
        // at least 7 digits, so dates and IDs don't sneak in
        "extract_phones" => extract(text, &PHONE, 7, |s| s.trim().to_string()),
        "extract_unique_words" => unique_words(text),
        _ => return Err(format!("unknown operation: {id}")),
    })
}

// ---------- helpers ----------

/// Apply `f` to each line, keeping the text's line structure (and a final newline, if any).
fn map_lines(text: &str, f: impl Fn(&str) -> String) -> String {
    text.split('\n').map(|l| f(l)).collect::<Vec<_>>().join("\n")
}

fn is_emojiish(c: char) -> bool {
    matches!(c as u32, 0x1F000..=0x1FAFF | 0x2600..=0x27BF | 0x2B00..=0x2BFF | 0xFE0F | 0x2194..=0x21FF | 0x2300..=0x23FF)
}

/// How many hidden characters and odd spaces `text` holds: exactly what Smart Clean
/// removes or replaces, including a stray zero-width joiner but not one inside an emoji
/// (review #17: the count and the highlights now agree with the cleaning).
pub fn hidden_count(text: &str) -> usize {
    let chars: Vec<char> = text.chars().collect();
    chars
        .iter()
        .enumerate()
        .filter(|&(i, &c)| {
            if c == '\u{200D}' {
                let prev = i.checked_sub(1).map(|j| chars[j]);
                return !(prev.is_some_and(is_emojiish) && chars.get(i + 1).copied().is_some_and(is_emojiish));
            }
            is_invisible(c) || c == '\r' || is_odd_space(c)
        })
        .count()
}

/// Characters that never belong in pasted text. ZWJ is handled separately (emoji need it).
pub fn is_invisible(c: char) -> bool {
    matches!(c as u32,
        0x200B | 0x200C | 0x200E | 0x200F | 0x2060..=0x2064 | 0xFEFF | 0x00AD | 0x180E | 0xFFFC
        | 0x202A..=0x202E | 0x2066..=0x2069 | 0x061C | 0x115F | 0x1160 | 0x3164 | 0xFFA0)
        || (c.is_control() && c != '\n' && c != '\t')
}

pub fn is_odd_space(c: char) -> bool {
    matches!(c as u32, 0x00A0 | 0x1680 | 0x2000..=0x200A | 0x202F | 0x205F | 0x3000)
}

pub fn fix_line_breaks(text: &str) -> String {
    text.replace("\r\n", "\n").replace(['\r', '\u{2028}', '\u{2029}', '\u{0085}', '\u{000B}', '\u{000C}'], "\n")
}

pub fn remove_invisible(text: &str) -> String {
    let text = fix_line_breaks(text);
    let chars: Vec<char> = text.chars().collect();
    let mut out = String::with_capacity(text.len());
    for (i, &c) in chars.iter().enumerate() {
        if c == '\u{200D}' {
            // keep the joiner only inside emoji sequences like 👨‍👩‍👧
            let prev = i.checked_sub(1).map(|j| chars[j]);
            let next = chars.get(i + 1).copied();
            if prev.is_some_and(is_emojiish) && next.is_some_and(is_emojiish) {
                out.push(c);
            }
            continue;
        }
        if !is_invisible(c) {
            out.push(c);
        }
    }
    out
}

pub fn normalize_spaces(text: &str) -> String {
    text.chars().map(|c| if is_odd_space(c) { ' ' } else { c }).collect()
}

static SPACE_RUN: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"(\S)[ \t]{2,}").unwrap());

fn remove_extra_spaces(text: &str) -> String {
    map_lines(text, |l| SPACE_RUN.replace_all(l, "$1 ").trim_end().to_string())
}

fn remove_empty_lines(text: &str) -> String {
    text.split('\n').filter(|l| !l.trim().is_empty()).collect::<Vec<_>>().join("\n")
}

fn collapse_blank_lines(text: &str) -> String {
    let mut out: Vec<&str> = Vec::new();
    let mut blank = false;
    for l in text.split('\n') {
        let is_blank = l.trim().is_empty();
        if is_blank && blank {
            continue;
        }
        blank = is_blank;
        out.push(if is_blank { "" } else { l });
    }
    out.join("\n")
}

/// Trim blank lines from both ends of the document (spaces at the very start of a first line stay).
fn trim_document(text: &str) -> String {
    let lines: Vec<&str> = text.split('\n').collect();
    let start = lines.iter().position(|l| !l.trim().is_empty());
    let end = lines.iter().rposition(|l| !l.trim().is_empty());
    match (start, end) {
        (Some(s), Some(e)) => lines[s..=e].join("\n"),
        _ => String::new(),
    }
}

/// What Smart Clean does with quotes (Settings → "Quotes in Smart Clean").
#[derive(Clone, Copy, PartialEq, Debug)]
pub enum QuoteMode {
    Straight,
    Keep,
    Curly,
}

impl QuoteMode {
    pub fn from_opts(opts: &Value) -> QuoteMode {
        match opts.get("smart_quotes").and_then(Value::as_str) {
            Some("keep") => QuoteMode::Keep,
            Some("curly") => QuoteMode::Curly,
            _ => QuoteMode::Straight,
        }
    }
}

pub fn smart_clean_with(text: &str, quotes: QuoteMode) -> String {
    let t = remove_invisible(text);
    let t = normalize_spaces(&t);
    let t = match quotes {
        QuoteMode::Straight => quotes_straight(&t),
        QuoteMode::Curly => quotes_curly(&t),
        QuoteMode::Keep => t,
    };
    let t = remove_quote_bars(&t);
    let t = remove_extra_spaces(&t);
    let t = collapse_blank_lines(&t);
    trim_document(&t)
}

pub fn compact(text: &str, quotes: QuoteMode) -> String {
    remove_empty_lines(&join_paragraphs(&smart_clean_with(text, quotes)))
}

static LIST_START: LazyLock<Regex> =
    LazyLock::new(|| Regex::new(r"^\s*([-*+•◦▪‣·–—]\s|\d{1,3}[.)]\s|[a-zA-Z][.)]\s|#{1,6}\s|>|\|)").unwrap());

/// Rejoin hard-wrapped lines. A line stays on its own if it (or the next) is blank, a list
/// item, a heading, a quote or a table row.
fn join_paragraphs(text: &str) -> String {
    let mut out = String::new();
    let mut prev_joinable = false;
    for (i, line) in text.split('\n').enumerate() {
        let trimmed = line.trim();
        let starts_block = trimmed.is_empty() || LIST_START.is_match(line);
        if i > 0 {
            if prev_joinable && !starts_block {
                // "exam-" + "ple" → "example" when the break looks like hyphenation
                let hyphenated = out.ends_with('-')
                    && out.chars().rev().nth(1).is_some_and(char::is_alphabetic)
                    && trimmed.chars().next().is_some_and(char::is_lowercase);
                if hyphenated {
                    out.pop();
                } else {
                    while out.ends_with(' ') {
                        out.pop();
                    }
                    out.push(' ');
                }
                out.push_str(trimmed);
                prev_joinable = true;
                continue;
            }
            out.push('\n');
        }
        out.push_str(line);
        prev_joinable = !trimmed.is_empty() && !trimmed.starts_with('#') && !trimmed.starts_with('|');
    }
    out
}

fn remove_line_breaks(text: &str) -> String {
    text.split_whitespace().collect::<Vec<_>>().join(" ")
}

static SENTENCE_END: LazyLock<Regex> = LazyLock::new(|| Regex::new(r#"([.!?…]["'”’)\]]*)\s+"#).unwrap());

fn split_sentences(text: &str) -> String {
    text.split('\n').map(|l| SENTENCE_END.replace_all(l.trim_end(), "$1\n").into_owned()).collect::<Vec<_>>().join("\n")
}

fn spaces_to_returns(text: &str) -> String {
    text.split('\n').map(|l| l.split_whitespace().collect::<Vec<_>>().join("\n")).collect::<Vec<_>>().join("\n")
}

fn single_to_double_returns(text: &str) -> String {
    text.split('\n').filter(|l| !l.trim().is_empty()).collect::<Vec<_>>().join("\n\n")
}

fn expand_tabs(line: &str, width: usize) -> String {
    let mut out = String::new();
    let mut col = 0;
    for c in line.chars() {
        if c == '\t' {
            let n = width - col % width;
            out.push_str(&" ".repeat(n));
            col += n;
        } else {
            out.push(c);
            col += 1;
        }
    }
    out
}

fn spaces_to_tabs(line: &str, width: usize) -> String {
    let lead = line.len() - line.trim_start_matches(' ').len();
    format!("{}{}{}", "\t".repeat(lead / width), " ".repeat(lead % width), &line[lead..])
}

fn indent_less(line: &str, width: usize) -> String {
    if let Some(rest) = line.strip_prefix('\t') {
        return rest.to_string();
    }
    let lead = (line.len() - line.trim_start_matches(' ').len()).min(width);
    line[lead..].to_string()
}

// ---------- quotes ----------

pub fn quotes_straight(text: &str) -> String {
    text.chars()
        .map(|c| match c {
            '‘' | '’' | '‚' | '‛' | '′' | '‹' | '›' => '\'',
            '“' | '”' | '„' | '‟' | '″' | '«' | '»' | '「' | '」' | '『' | '』' => '"',
            _ => c,
        })
        .collect::<String>()
}

fn opens_quote(prev: Option<char>) -> bool {
    match prev {
        None => true,
        Some(p) => p.is_whitespace() || "([{<—–-/“‘«‹「『".contains(p),
    }
}

/// Typographer's quotes: “double”, ‘single’, and don’t → apostrophe.
pub fn quotes_curly(text: &str) -> String {
    let straight = quotes_straight(text);
    let chars: Vec<char> = straight.chars().collect();
    let mut out = String::with_capacity(straight.len() + 16);
    for (i, &c) in chars.iter().enumerate() {
        let prev = i.checked_sub(1).map(|j| chars[j]);
        match c {
            '"' => out.push(if opens_quote(prev) { '“' } else { '”' }),
            '\'' => {
                let next = chars.get(i + 1).copied();
                let in_word = prev.is_some_and(char::is_alphanumeric) && next.is_some_and(char::is_alphanumeric);
                // ’90s, ’em: apostrophe before digits/word at a word start
                let elision = opens_quote(prev) && next.is_some_and(|n| n.is_ascii_digit());
                out.push(if in_word || elision || !opens_quote(prev) { '’' } else { '‘' });
            }
            _ => out.push(c),
        }
    }
    out
}

/// Re-map curly quotes to another style. `[dbl_open, dbl_close, sgl_open, sgl_close]`.
/// Apostrophes inside words stay as ’.
fn quotes_map(text: &str, style: [char; 4]) -> String {
    let curly = quotes_curly(text);
    let chars: Vec<char> = curly.chars().collect();
    chars
        .iter()
        .enumerate()
        .map(|(i, &c)| {
            let prev = i.checked_sub(1).map(|j| chars[j]);
            let next = chars.get(i + 1).copied();
            match c {
                '“' => style[0],
                '”' => style[1],
                '‘' => style[2],
                '’' if prev.is_some_and(char::is_alphanumeric) && next.is_some_and(char::is_alphanumeric) => '’',
                '’' => style[3],
                _ => c,
            }
        })
        .collect()
}

fn single_to_double(text: &str) -> String {
    let chars: Vec<char> = text.chars().collect();
    chars
        .iter()
        .enumerate()
        .map(|(i, &c)| {
            let prev = i.checked_sub(1).map(|j| chars[j]);
            let next = chars.get(i + 1).copied();
            let apostrophe = prev.is_some_and(char::is_alphanumeric) && next.is_some_and(char::is_alphanumeric);
            match c {
                '\'' if !apostrophe => '"',
                '‘' => '“',
                '’' if !apostrophe => '”',
                _ => c,
            }
        })
        .collect()
}

// ---------- case ----------

fn sentence_case(text: &str) -> String {
    let lower = text.to_lowercase();
    let mut out = String::with_capacity(lower.len());
    let mut cap_next = true;
    let chars: Vec<char> = lower.chars().collect();
    for (i, &c) in chars.iter().enumerate() {
        if cap_next && c.is_alphabetic() {
            out.extend(c.to_uppercase());
            cap_next = false;
            continue;
        }
        // standalone "i" and "i'm"
        if c == 'i' {
            let prev = i.checked_sub(1).map(|j| chars[j]);
            let next = chars.get(i + 1).copied();
            if !prev.is_some_and(char::is_alphanumeric) && !next.is_some_and(char::is_alphanumeric) {
                out.push('I');
                continue;
            }
        }
        out.push(c);
        if matches!(c, '.' | '!' | '?' | '…') || (c == '\n' && chars.get(i + 1) == Some(&'\n')) {
            cap_next = true;
        }
    }
    out
}

const SMALL_WORDS: &[&str] = &[
    "a", "an", "the", "and", "but", "or", "nor", "for", "so", "yet", "as", "at", "by", "in", "of", "off", "on", "per", "to", "up",
    "via", "vs", "vs.", "with", "from", "into", "onto", "over",
];

fn title_case(text: &str) -> String {
    let shouting = !text.chars().any(char::is_lowercase);
    let base = if shouting { text.to_lowercase() } else { text.to_string() };
    base.split('\n').map(title_line).collect::<Vec<_>>().join("\n")
}

fn title_line(line: &str) -> String {
    let words: Vec<(usize, &str)> = line.split_word_bound_indices().collect();
    let real: Vec<usize> = words.iter().enumerate().filter(|(_, (_, w))| w.chars().any(char::is_alphanumeric)).map(|(i, _)| i).collect();
    let (first, last) = (real.first().copied(), real.last().copied());
    let mut out = String::with_capacity(line.len());
    let mut after_colon = false;
    for (i, (_, w)) in words.iter().enumerate() {
        if !w.chars().any(char::is_alphanumeric) {
            if w.contains(':') || w.contains('—') {
                after_colon = true;
            }
            out.push_str(w);
            continue;
        }
        let lower = w.to_lowercase();
        let is_acronym = w.chars().filter(|c| c.is_alphabetic()).all(char::is_uppercase) && w.chars().count() > 1;
        let mixed = w.chars().skip(1).any(char::is_uppercase) && w.chars().any(char::is_lowercase);
        let edge = Some(i) == first || Some(i) == last || after_colon;
        after_colon = false;
        if is_acronym || mixed {
            out.push_str(w);
        } else if !edge && SMALL_WORDS.contains(&lower.as_str()) {
            out.push_str(&lower);
        } else {
            let mut cs = w.chars();
            if let Some(c) = cs.next() {
                out.extend(c.to_uppercase());
                out.push_str(cs.as_str());
            }
        }
    }
    out
}

fn random_case(text: &str) -> String {
    let mut seed = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_nanos() as u64).unwrap_or(7) | 1;
    text.chars()
        .map(|c| {
            seed ^= seed << 13;
            seed ^= seed >> 7;
            seed ^= seed << 17;
            if seed & 1 == 0 { c.to_uppercase().collect::<String>() } else { c.to_lowercase().collect() }
        })
        .collect()
}

// ---------- remove / add ----------

fn remove_duplicate_lines(text: &str) -> String {
    let mut seen = HashSet::new();
    text.split('\n')
        .filter(|l| l.trim().is_empty() || seen.insert(l.trim_end().to_string()))
        .collect::<Vec<_>>()
        .join("\n")
}

/// "the the" → "the" (case-insensitive, only when the words are next to each other).
fn remove_duplicate_words(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    let mut last_word: Option<String> = None;
    let mut pending_space = String::new();
    for piece in text.split_word_bounds() {
        if piece.chars().all(|c| c == ' ' || c == '\t') {
            pending_space.push_str(piece);
            continue;
        }
        let is_word = piece.chars().any(char::is_alphanumeric);
        if is_word && last_word.as_deref() == Some(piece.to_lowercase().as_str()) && !pending_space.is_empty() {
            pending_space.clear();
            continue;
        }
        out.push_str(&pending_space);
        pending_space.clear();
        out.push_str(piece);
        last_word = if is_word { Some(piece.to_lowercase()) } else { None };
    }
    out.push_str(&pending_space);
    out
}

static LINE_NUMBER: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"^(\s*)(?:\d{1,6}[.):\]](?:\s+|$)|\d{1,6}\t)").unwrap());
/// Bars a terminal or chat app draws in front of quoted lines (│ ▌ ┃ ▎ …). Folder-tree
/// diagrams (`│   ├── src`) use the same bar on purpose, so a bar followed by more
/// box-drawing is left alone. After removing them, the quoted block is dedented together.
const QUOTE_BARS: &[char] = &['│', '┃', '║', '▌', '▍', '▎', '▏', '▐', '┆', '┇', '┊', '┋', '╎', '╏', '❘', '❙', '❚', '⎸', '⎹', '▕', '｜'];

fn remove_quote_bars(text: &str) -> String {
    let lines: Vec<&str> = text.split('\n').collect();
    let mut out: Vec<String> = Vec::with_capacity(lines.len());
    let mut barred: Vec<bool> = Vec::with_capacity(lines.len());
    for line in &lines {
        let trimmed = line.trim_start_matches([' ', '\t']);
        let mut rest = trimmed;
        let mut stripped = false;
        while let Some(c) = rest.chars().next().filter(|c| QUOTE_BARS.contains(c)) {
            let after = &rest[c.len_utf8()..];
            let next_visible = after.trim_start().chars().next();
            if next_visible.is_some_and(|n| ('\u{2500}'..='\u{257F}').contains(&n)) {
                break; // tree / table drawing, not a quote
            }
            rest = after.strip_prefix(' ').unwrap_or(after);
            stripped = true;
        }
        out.push(if stripped { rest.to_string() } else { line.to_string() });
        barred.push(stripped);
    }
    // dedent each run of quoted lines by its shared indentation (keeps lists inside quotes aligned)
    let indent = |l: &String| l.len() - l.trim_start_matches(' ').len();
    let mut i = 0;
    while i < out.len() {
        if !barred[i] {
            i += 1;
            continue;
        }
        let end = (i..out.len()).find(|&j| !barred[j]).unwrap_or(out.len());
        let common = out[i..end].iter().filter(|l| !l.trim().is_empty()).map(indent).min().unwrap_or(0);
        for l in &mut out[i..end] {
            *l = if l.trim().is_empty() { String::new() } else { l[common..].to_string() };
        }
        i = end;
    }
    out.join("\n")
}

static QUOTE_PREFIX: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"^(\s*)(?:>\s?)+").unwrap());

fn add_line_numbers(text: &str) -> String {
    let lines: Vec<&str> = text.split('\n').collect();
    let width = lines.len().to_string().len();
    lines.iter().enumerate().map(|(i, l)| format!("{:>width$}. {l}", i + 1)).collect::<Vec<_>>().join("\n")
}

// ---------- sort / reverse ----------

/// Lowercased runs of digits and non-digits: "Item 10b" → ["item ", "10", "b"].
fn chunks(s: &str) -> Vec<(bool, String)> {
    let mut v: Vec<(bool, String)> = Vec::new();
    for c in s.to_lowercase().chars() {
        let d = c.is_ascii_digit();
        match v.last_mut() {
            Some((kind, buf)) if *kind == d => buf.push(c),
            _ => v.push((d, c.to_string())),
        }
    }
    v
}

/// Natural, case-insensitive comparison: "item 2" < "item 10".
fn cmp_chunks(ca: &[(bool, String)], cb: &[(bool, String)], a: &str, b: &str) -> std::cmp::Ordering {
    for (x, y) in ca.iter().zip(cb.iter()) {
        let ord = if x.0 && y.0 {
            let (xt, yt) = (x.1.trim_start_matches('0'), y.1.trim_start_matches('0'));
            xt.len().cmp(&yt.len()).then_with(|| xt.cmp(yt))
        } else {
            x.1.cmp(&y.1)
        };
        if ord != std::cmp::Ordering::Equal {
            return ord;
        }
    }
    ca.len().cmp(&cb.len()).then_with(|| a.cmp(b))
}

/// A line with its chunks worked out once, for sorting (review #20).
#[derive(PartialEq, Eq)]
struct NaturalKey(Vec<(bool, String)>, String);
impl NaturalKey {
    fn new(s: &str) -> Self {
        NaturalKey(chunks(s), s.to_string())
    }
}
impl Ord for NaturalKey {
    fn cmp(&self, other: &Self) -> std::cmp::Ordering {
        cmp_chunks(&self.0, &other.0, &self.1, &other.1)
    }
}
impl PartialOrd for NaturalKey {
    fn partial_cmp(&self, other: &Self) -> Option<std::cmp::Ordering> {
        Some(self.cmp(other))
    }
}

fn sort_lines(text: &str, reverse: bool) -> String {
    let trailing = text.ends_with('\n');
    let mut lines: Vec<&str> = text.trim_end_matches('\n').split('\n').collect();
    // Each line's sort key is built once, not on every comparison (review #20).
    lines.sort_by_cached_key(|l| NaturalKey::new(l));
    if reverse {
        lines.reverse();
    }
    let mut out = lines.join("\n");
    if trailing {
        out.push('\n');
    }
    out
}

fn sort_words(line: &str) -> String {
    let mut words: Vec<&str> = line.split_whitespace().collect();
    words.sort_by_cached_key(|w| NaturalKey::new(w));
    words.join(" ")
}

fn reverse_lines(text: &str) -> String {
    let trailing = text.ends_with('\n');
    let mut lines: Vec<&str> = text.trim_end_matches('\n').split('\n').collect();
    lines.reverse();
    let mut out = lines.join("\n");
    if trailing {
        out.push('\n');
    }
    out
}

// ---------- convert ----------

const URL_SET: &percent_encoding::AsciiSet =
    &percent_encoding::NON_ALPHANUMERIC.remove(b'-').remove(b'_').remove(b'.').remove(b'~');

fn rot13(c: char) -> char {
    match c {
        'a'..='z' => (((c as u8 - b'a' + 13) % 26) + b'a') as char,
        'A'..='Z' => (((c as u8 - b'A' + 13) % 26) + b'A') as char,
        _ => c,
    }
}

fn emoji_to_text(text: &str) -> String {
    text.graphemes(true)
        .map(|g| {
            let found = emojis::get(g).or_else(|| emojis::get(&g.replace('\u{FE0F}', "")));
            match found {
                Some(e) if g.chars().any(|c| !c.is_ascii()) => format!("[{}]", e.name()),
                _ => g.to_string(),
            }
        })
        .collect()
}

const FLIP: &[(char, char)] = &[
    ('a', 'ɐ'), ('b', 'q'), ('c', 'ɔ'), ('d', 'p'), ('e', 'ǝ'), ('f', 'ɟ'), ('g', 'ƃ'), ('h', 'ɥ'), ('i', 'ı'), ('j', 'ɾ'),
    ('k', 'ʞ'), ('l', 'l'), ('m', 'ɯ'), ('n', 'u'), ('o', 'o'), ('p', 'd'), ('q', 'b'), ('r', 'ɹ'), ('s', 's'), ('t', 'ʇ'),
    ('u', 'n'), ('v', 'ʌ'), ('w', 'ʍ'), ('x', 'x'), ('y', 'ʎ'), ('z', 'z'), ('A', '∀'), ('B', 'ᗺ'), ('C', 'Ɔ'), ('D', 'ᗡ'),
    ('E', 'Ǝ'), ('F', 'Ⅎ'), ('G', '⅁'), ('H', 'H'), ('I', 'I'), ('J', 'ſ'), ('K', 'ꓘ'), ('L', '˥'), ('M', 'W'), ('N', 'N'),
    ('O', 'O'), ('P', 'Ԁ'), ('Q', 'Ὁ'), ('R', 'ᴚ'), ('S', 'S'), ('T', '⊥'), ('U', '∩'), ('V', 'Λ'), ('W', 'M'), ('X', 'X'),
    ('Y', '⅄'), ('Z', 'Z'), ('1', 'Ɩ'), ('2', 'ᄅ'), ('3', 'Ɛ'), ('4', 'ㄣ'), ('5', 'ϛ'), ('6', '9'), ('7', 'ㄥ'), ('8', '8'),
    ('9', '6'), ('0', '0'), ('.', '˙'), (',', '\''), ('\'', ','), ('"', '„'), ('!', '¡'), ('?', '¿'), ('(', ')'), (')', '('),
    ('[', ']'), (']', '['), ('{', '}'), ('}', '{'), ('<', '>'), ('>', '<'), ('_', '‾'), ('&', '⅋'), (';', '؛'),
];

fn upside_down(text: &str) -> String {
    let lines: Vec<String> = text
        .split('\n')
        // Whole graphemes, so accents and emoji stay in one piece (review #20).
        .map(|l| {
            l.graphemes(true)
                .rev()
                .map(|g| {
                    let mut cs = g.chars();
                    match (cs.next(), cs.next()) {
                        (Some(c), None) => FLIP.iter().find(|(a, _)| *a == c).map_or(c, |(_, b)| *b).to_string(),
                        _ => g.to_string(),
                    }
                })
                .collect()
        })
        .collect();
    lines.into_iter().rev().collect::<Vec<_>>().join("\n")
}

fn mirror_line(line: &str) -> String {
    line.graphemes(true)
        .rev()
        .map(|g| match g {
            "(" => ")",
            ")" => "(",
            "[" => "]",
            "]" => "[",
            "{" => "}",
            "}" => "{",
            "<" => ">",
            ">" => "<",
            "/" => "\\",
            "\\" => "/",
            _ => g,
        })
        .collect()
}

// One pattern per element, so <style>…</style> can't run on to a later </head>
// (Rust's regex can't match an opening tag name to its closing one; review #11).
// Comments go first; <head> last, after the elements that can sit inside it.
static SCRIPT_STYLE: LazyLock<Vec<Regex>> = LazyLock::new(|| {
    let mut v = vec![Regex::new(r"(?s)<!--.*?-->").unwrap()];
    for tag in ["script", "style", "noscript", "template", "head"] {
        v.push(Regex::new(&format!(r"(?is)<{tag}\b[^>]*>.*?</{tag}\s*>")).unwrap());
    }
    v
});
static TAG: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"(?s)<(/?)([a-zA-Z][a-zA-Z0-9]*)\b[^>]*>").unwrap());
static ENTITY: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"&(#[0-9]{1,7}|#[xX][0-9a-fA-F]{1,6}|[a-zA-Z][a-zA-Z0-9]{1,31});").unwrap());

fn decode_entity(name: &str) -> Option<String> {
    if let Some(num) = name.strip_prefix('#') {
        let n = match num.strip_prefix(['x', 'X']) {
            Some(hex) => u32::from_str_radix(hex, 16).ok()?,
            None => num.parse().ok()?,
        };
        return char::from_u32(n).map(String::from);
    }
    Some(
        match name {
            "amp" => "&", "lt" => "<", "gt" => ">", "quot" => "\"", "apos" => "'", "nbsp" => " ", "ensp" | "emsp" | "thinsp" => " ",
            "ndash" => "–", "mdash" => "—", "hellip" => "…", "lsquo" => "‘", "rsquo" => "’", "ldquo" => "“", "rdquo" => "”",
            "laquo" => "«", "raquo" => "»", "bull" => "•", "middot" => "·", "copy" => "©", "reg" => "®", "trade" => "™",
            "deg" => "°", "plusmn" => "±", "times" => "×", "divide" => "÷", "frac12" => "½", "frac14" => "¼", "frac34" => "¾",
            "cent" => "¢", "pound" => "£", "euro" => "€", "yen" => "¥", "sect" => "§", "para" => "¶", "shy" => "",
            "zwj" | "zwnj" | "lrm" | "rlm" => "", "rarr" => "→", "larr" => "←", "uarr" => "↑", "darr" => "↓", "check" => "✓",
            "eacute" => "é", "egrave" => "è", "aacute" => "á", "agrave" => "à", "iacute" => "í", "oacute" => "ó", "uacute" => "ú",
            "ntilde" => "ñ", "uuml" => "ü", "ouml" => "ö", "auml" => "ä", "ccedil" => "ç", "szlig" => "ß", "prime" => "′",
            _ => return None,
        }
        .to_string(),
    )
}

const BLOCK_TAGS: &[&str] = &[
    "p", "div", "section", "article", "header", "footer", "main", "aside", "nav", "blockquote", "pre", "ul", "ol", "table",
    "h1", "h2", "h3", "h4", "h5", "h6", "form", "figure", "figcaption", "hr", "dl", "dt", "dd", "address",
];

fn html_to_text(html: &str) -> String {
    let html = fix_line_breaks(html);
    let html = SCRIPT_STYLE.iter().fold(html, |h, re| re.replace_all(&h, "").into_owned());
    // Source line breaks are just whitespace in HTML (outside <pre>, which we keep simple).
    let flattened = html.replace('\n', " ");
    let mut out = String::with_capacity(flattened.len());
    let mut last = 0;
    for cap in TAG.captures_iter(&flattened) {
        let m = cap.get(0).unwrap();
        out.push_str(&flattened[last..m.start()]);
        last = m.end();
        let closing = &cap[1] == "/";
        let tag = cap[2].to_lowercase();
        match tag.as_str() {
            "br" => out.push('\n'),
            "li" if !closing => out.push_str("\n• "),
            "tr" => out.push('\n'),
            "td" | "th" if closing => out.push('\t'),
            t if BLOCK_TAGS.contains(&t) => out.push_str("\n\n"),
            _ => {}
        }
    }
    out.push_str(&flattened[last..]);
    let decoded = ENTITY.replace_all(&out, |c: &regex::Captures| decode_entity(&c[1]).unwrap_or_else(|| c[0].to_string()));
    let lines = decoded.split('\n').map(|l| SPACE_RUN.replace_all(l.trim(), "$1 ").replace("\t ", "\t")).collect::<Vec<_>>().join("\n");
    trim_document(&collapse_blank_lines(&remove_invisible(&normalize_spaces(&lines))))
}

// ---------- extract ----------

static LINK: LazyLock<Regex> =
    LazyLock::new(|| Regex::new(r#"(?i)\b(?:https?://|ftp://|www\.)[^\s<>"'`{}|\\^]+"#).unwrap());
static EMAIL: LazyLock<Regex> =
    LazyLock::new(|| Regex::new(r"(?i)\b[a-z0-9._%+-]+@[a-z0-9-]+(?:\.[a-z0-9-]+)*\.[a-z]{2,}\b").unwrap());
static PHONE: LazyLock<Regex> = LazyLock::new(|| {
    Regex::new(r"(?:\+\d{1,3}[\s.-]?)?(?:\(\d{2,4}\)|\b\d{2,4})[\s.-]?\d{3,4}[\s.-]?\d{3,4}\b(?:\s?(?:x|ext\.?)\s?\d{1,5})?").unwrap()
});

fn trim_link(s: &str) -> String {
    let mut s = s.trim_end_matches(['.', ',', ';', ':', '!', '?', '\'', '"', '’', '”']).to_string();
    // drop an unbalanced closing bracket the sentence wrapped around the link
    while (s.ends_with(')') && s.matches('(').count() < s.matches(')').count())
        || (s.ends_with(']') && s.matches('[').count() < s.matches(']').count())
    {
        s.pop();
    }
    s
}

fn extract(text: &str, re: &Regex, min_digits: usize, clean: impl Fn(&str) -> String) -> String {
    let mut seen = HashSet::new();
    re.find_iter(text)
        .map(|m| clean(m.as_str()))
        .filter(|s| {
            s.chars().filter(char::is_ascii_digit).count() >= min_digits && !s.is_empty() && seen.insert(s.to_lowercase())
        })
        .collect::<Vec<_>>()
        .join("\n")
}

fn unique_words(text: &str) -> String {
    let mut seen = HashSet::new();
    text.unicode_words()
        .filter(|w| seen.insert(w.to_lowercase()))
        .collect::<Vec<_>>()
        .join("\n")
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn run(id: &str, t: &str) -> String {
        apply(id, t, &json!({})).unwrap()
    }

    #[test]
    fn every_catalog_op_runs() {
        let sample = "Hello  “World”…\u{200B} visit https://x.com, mail a@b.co\n\n\n\tcall (281) 479-4277 😀\n";
        for o in CATALOG {
            assert!(apply(o.id, sample, &json!({})).is_ok(), "{}", o.id);
            assert!(apply(o.id, "", &json!({})).is_ok(), "{} on empty", o.id);
        }
    }

    #[test]
    fn smart_clean_basics() {
        let dirty = "\u{FEFF}  \n Hello\u{00A0}there\u{200B}  friend \r\n\r\n\r\n“quoted” it’s\u{00AD}fine \n\n";
        assert_eq!(smart_clean_with(dirty, QuoteMode::Straight), " Hello there friend\n\n\"quoted\" it'sfine");
    }

    #[test]
    fn smart_clean_quote_modes() {
        let t = "“Hi” it’s \"me\"";
        assert_eq!(apply("smart_clean", t, &json!({})).unwrap(), "\"Hi\" it's \"me\"");
        assert_eq!(apply("smart_clean", t, &json!({"smart_quotes": "keep"})).unwrap(), t);
        assert_eq!(apply("smart_clean", t, &json!({"smart_quotes": "curly"})).unwrap(), "“Hi” it’s “me”");
    }

    #[test]
    fn quote_bars() {
        let pasted = "ST,\n│\n│  Sorry for the slow reply.\n│\n│  A few things:\n│  1. Hold points.\n│     indented more\nThanks\n▌ other bar";
        assert_eq!(run("remove_quote_bars", pasted), "ST,\n\nSorry for the slow reply.\n\nA few things:\n1. Hold points.\n   indented more\nThanks\nother bar");
        let tree = "src\n│   ├── main.rs\n│   └── ops.rs\n└── ui";
        assert_eq!(run("remove_quote_bars", tree), tree);
        assert_eq!(run("smart_clean", "│ Hello  there\n│ friend"), "Hello there\nfriend");
    }

    #[test]
    fn keeps_emoji_zwj() {
        let family = "👨\u{200D}👩\u{200D}👧";
        assert_eq!(remove_invisible(family), family);
        assert_eq!(remove_invisible("a\u{200D}b"), "ab");
    }

    #[test]
    fn indentation_survives_extra_space_removal() {
        assert_eq!(run("remove_extra_spaces", "    x  =   1   "), "    x = 1");
    }

    #[test]
    fn join_wrapped_lines() {
        let t = "This is a long\nwrapped para-\ngraph here.\n\n- item one\n- item two\n# Head\nnext line";
        assert_eq!(join_paragraphs(t), "This is a long wrapped paragraph here.\n\n- item one\n- item two\n# Head\nnext line");
    }

    #[test]
    fn curly_quotes() {
        assert_eq!(quotes_curly("\"Hi,\" she said. 'Don't' in the '90s"), "“Hi,” she said. ‘Don’t’ in the ’90s");
        assert_eq!(quotes_straight("“a” ‘b’ «c»"), "\"a\" 'b' \"c\"");
        assert_eq!(run("quotes_angle", "\"hi\" don't"), "«hi» don’t");
        assert_eq!(run("single_to_double", "'hi' don't"), "\"hi\" don't");
    }

    #[test]
    fn case_ops() {
        assert_eq!(sentence_case("HELLO THERE. i am here! ok"), "Hello there. I am here! Ok");
        assert_eq!(title_case("the lord of the rings: the return of NASA"), "The Lord of the Rings: The Return of NASA");
        assert_eq!(title_case("A TALE OF TWO CITIES"), "A Tale of Two Cities");
    }

    #[test]
    fn duplicates() {
        assert_eq!(run("remove_duplicate_words", "the the cat sat sat on The the mat"), "the cat sat on The mat");
        assert_eq!(run("remove_duplicate_lines", "a\nb\na\n\n\nb"), "a\nb\n\n");
    }

    #[test]
    fn numbers_and_quotes_prefixes() {
        assert_eq!(run("add_line_numbers", "a\nb"), "1. a\n2. b");
        assert_eq!(run("remove_line_numbers", "1. a\n 2) b\n2026 was good"), "a\n b\n2026 was good");
        assert_eq!(run("remove_quote_prefix", "> > hi\n>there"), "hi\nthere");
    }

    #[test]
    fn natural_sort() {
        assert_eq!(run("sort_lines", "item 10\nItem 2\nitem 1"), "item 1\nItem 2\nitem 10");
        assert_eq!(run("sort_words", "b10 a b2"), "a b2 b10");
        assert_eq!(run("reverse_lines", "a\nb\nc\n"), "c\nb\na\n");
    }

    #[test]
    fn tabs() {
        assert_eq!(run("tabs_to_spaces", "\tx\ty"), "    x   y");
        assert_eq!(run("spaces_to_tabs", "      x"), "\t  x");
        assert_eq!(run("indent_less", "\tx\n  y\n      z"), "x\ny\n  z");
    }

    #[test]
    fn html() {
        let h = "<html><head><title>T</title><style>p{}</style></head><body><h1>Title</h1>\n<p>Fish &amp; chips&nbsp;&#8212; <b>bold</b></p><ul><li>one</li><li>two</li></ul><script>x()</script></body></html>";
        assert_eq!(html_to_text(h), "Title\n\nFish & chips — bold\n\n• one\n• two");
        // A <style> inside <head> can't end the head early and leak the title (review #11).
        assert_eq!(html_to_text("<head><style>p{}</style><title>Secret</title></head><body>Hi</body>"), "Hi");
        // An unclosed <style> no longer swallows everything up to a later </script>.
        assert!(html_to_text("<style>p{} <p>Keep me</p><script>x()</script>").contains("Keep me"));
    }

    #[test]
    fn convert_ops() {
        assert_eq!(run("url_encode", "a b&c"), "a%20b%26c");
        assert_eq!(run("url_decode", "a%20b%26c"), "a b&c");
        assert_eq!(run("rot13", "Hello"), "Uryyb");
        assert_eq!(run("emoji_to_text", "hi 😀"), "hi [grinning face]");
        assert_eq!(run("upside_down", "hi"), "ıɥ");
        // Accents and emoji stay whole (review #20).
        assert_eq!(run("upside_down", "e\u{301}👍🏽"), "👍🏽e\u{301}");
        assert_eq!(run("mirror", "(ab)"), "(ba)");
    }

    #[test]
    fn extraction() {
        let t = "See https://example.com/about). Or www.x.com, mail sam@example.com or SAM@example.com.\nCall 555-201-0147 or (555) 201-0199 on 2026-11-03.";
        assert_eq!(run("extract_links", t), "https://example.com/about\nwww.x.com");
        assert_eq!(run("extract_emails", t), "sam@example.com");
        assert_eq!(run("extract_phones", t), "555-201-0147\n(555) 201-0199");
        assert_eq!(run("extract_unique_words", "a b A c"), "a\nb\nc");
    }

    #[test]
    fn compact_and_lines() {
        assert_eq!(compact("Hello\nworld.\n\n\nNext  para\nhere.", QuoteMode::Straight), "Hello world.\nNext para here.");
        assert_eq!(run("single_to_double_returns", "a\nb\n\nc"), "a\n\nb\n\nc");
        assert_eq!(run("split_sentences", "One. Two! Three?"), "One.\nTwo!\nThree?");
        assert_eq!(run("dots_to_ellipsis", "wait..."), "wait…");
    }
}
