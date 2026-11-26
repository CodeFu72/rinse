// Find & Replace (plain or regex) plus document statistics. Match positions are
// returned as UTF-16 offsets because that's how the browser-side editor counts.

use crate::ops::{is_invisible, is_odd_space};
use regex::{NoExpand, Regex, RegexBuilder};
use serde_json::{Value, json};
use unicode_segmentation::UnicodeSegmentation;

const MAX_HIGHLIGHTS: usize = 5000;

pub struct Query {
    pub pattern: String,
    pub regex: bool,
    pub case: bool,
    pub word: bool,
}

impl Query {
    pub fn from_json(v: &Value) -> Query {
        Query {
            pattern: v["find"].as_str().unwrap_or_default().to_string(),
            regex: v["regex"].as_bool().unwrap_or(false),
            case: v["case"].as_bool().unwrap_or(false),
            word: v["word"].as_bool().unwrap_or(false),
        }
    }

    fn compile(&self) -> Result<Regex, String> {
        let mut p = if self.regex { self.pattern.clone() } else { regex::escape(&self.pattern) };
        if self.word {
            p = format!(r"\b(?:{p})\b");
        }
        RegexBuilder::new(&p)
            .case_insensitive(!self.case)
            .multi_line(true)
            .size_limit(20 << 20)
            .build()
            .map_err(|e| e.to_string().lines().last().unwrap_or("invalid pattern").trim().trim_start_matches("error: ").to_string())
    }
}

/// Byte offset → UTF-16 offset, walking forward once over sorted offsets.
fn utf16_positions(text: &str, bytes: &[usize]) -> Vec<usize> {
    let mut out = Vec::with_capacity(bytes.len());
    let (mut b, mut u) = (0usize, 0usize);
    let mut chars = text.char_indices().peekable();
    for &target in bytes {
        while b < target {
            match chars.next() {
                Some((_, c)) => {
                    b += c.len_utf8();
                    u += c.len_utf16();
                }
                None => break,
            }
        }
        out.push(u);
    }
    out
}

pub fn find(text: &str, q: &Query) -> Result<Value, String> {
    if q.pattern.is_empty() {
        return Ok(json!({ "count": 0, "ranges": [] }));
    }
    let re = q.compile()?;
    let mut bytes = Vec::new();
    let mut count = 0;
    for m in re.find_iter(text) {
        count += 1;
        if count <= MAX_HIGHLIGHTS && m.end() > m.start() {
            bytes.push(m.start());
            bytes.push(m.end());
        }
    }
    let pos = utf16_positions(text, &bytes);
    let ranges: Vec<[usize; 2]> = pos.chunks(2).map(|c| [c[0], c[1]]).collect();
    Ok(json!({ "count": count, "ranges": ranges }))
}

/// Replace every match. In regex mode `$1` / `${name}` refer to groups; otherwise the
/// replacement is used literally.
pub fn replace_all(text: &str, q: &Query, with: &str) -> Result<(String, usize), String> {
    if q.pattern.is_empty() {
        return Ok((text.to_string(), 0));
    }
    let re = q.compile()?;
    let count = re.find_iter(text).count();
    let out = if q.regex { re.replace_all(text, with) } else { re.replace_all(text, NoExpand(with)) };
    Ok((out.into_owned(), count))
}

pub fn stats(text: &str) -> Value {
    let words = text.unicode_words().count();
    let chars = text.graphemes(true).count();
    let spaces = text.chars().filter(|c| c.is_whitespace()).count();
    let lines = if text.is_empty() { 0 } else { text.split('\n').count() };
    let paragraphs = text.split("\n\n").filter(|p| !p.trim().is_empty()).count();
    let sentences = text
        .split_sentence_bounds()
        .filter(|s| s.chars().any(char::is_alphanumeric))
        .count();
    let hidden = text.chars().filter(|&c| c != '\u{200D}' && (is_invisible(c) || c == '\r') || is_odd_space(c)).count();
    json!({
        "chars": chars,
        "chars_no_spaces": chars.saturating_sub(spaces),
        "spaces": spaces,
        "words": words,
        "lines": lines,
        "paragraphs": paragraphs,
        "sentences": sentences,
        "hidden": hidden,
        // ~238 words a minute, a common adult silent-reading average
        "reading_seconds": (words as f64 / 238.0 * 60.0).round() as u64,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn q(p: &str, regex: bool) -> Query {
        Query { pattern: p.into(), regex, case: false, word: false }
    }

    #[test]
    fn utf16_offsets() {
        // 😀 is 2 UTF-16 units; "b" sits at 3
        let r = find("a😀b", &q("b", false)).unwrap();
        assert_eq!(r["ranges"][0], json!([3, 4]));
    }

    #[test]
    fn literal_vs_regex_replace() {
        assert_eq!(replace_all("a.b a.b", &q("a.b", false), "$1").unwrap(), ("$1 $1".into(), 2));
        assert_eq!(replace_all("2026-11-03", &q(r"(\d+)-(\d+)-(\d+)", true), "$2/$3/$1").unwrap().0, "11/03/2026");
        assert!(replace_all("x", &q("(", true), "").is_err());
    }

    #[test]
    fn whole_word_and_case() {
        let mut query = q("cat", false);
        query.word = true;
        assert_eq!(find("cat concat Cat", &query).unwrap()["count"], 2);
        query.case = true;
        assert_eq!(find("cat concat Cat", &query).unwrap()["count"], 1);
    }

    #[test]
    fn counts() {
        let s = stats("Hello world.\u{00A0}Two\u{200B}\n\nNext para.");
        assert_eq!(s["words"], 5);
        assert_eq!(s["paragraphs"], 2);
        assert_eq!(s["hidden"], 2);
    }
}
