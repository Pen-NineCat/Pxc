#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright(c) 2026-Present Pen-NineCat(PenNineCat)
# https://github.com/Pen-NineCat
"""mdBook 预处理器：把 Pxc 规范里的自定义写法展开成 HTML。

它做四件事，对应 Rust Reference 的 `tools/mdbook-spec`：

1. 规则 ID —— 单独一行 `r[storage.kinds]`，渲染成正文左边距里的灰色小标签，
   锚点为 `#r-storage.kinds`。规则 ID 是引用锚点，不随章节重排而失效。
   中英两版同一条规则用同一个 ID（标识符本身是英文），所以 ID 是跨语言对齐的；
   但只在同一本书内唯一——两本书各有一条 `storage.kinds` 是两回事，不算重复。

2. 提示块 —— `> [!WARNING]` 起头的引用块，渲染成按类型着色的圆角包围框
   （`<div class="alert">`），标题带图标。支持 NOTE / WARNING / EXAMPLE /
   INCOMPLETE / EVOLVING / DEPRECATED 六种。
   `> [!VERSION-x.y]` 是版本区别块，结构不同，由 render_version 单独展开。

3. 跨文件规则引用 —— 链接定义的目标若是一个已存在的规则 ID

       [三种存储期]: storage.kinds

   就展开成 `storage.html#r-storage.kinds`。同一个 ID 有多份时优先取本语言那一份，
   其次取同一本书里的一份，不跨书；正文因此不需要写语言目录。

4. 语言切换 —— 每页右上角注入「中文 / English」切换链接，按「同一本书 + 去掉语言
   目录后的相对路径」配对；配对页不存在时整块不输出。容器上的 `data-lang` 供
   `theme/cjk-search.js` 判断搜索结果的同语言加权。

章节路径按「书根 / 语言目录 / 正文」切分，例如 `Reference/zh/introduction.md`：书根
是语言目录之前的部分；没有语言目录的章节（根目录的 README.md 之类）不属于任何书。
配对、判重、缺译检查都按这三段走。

另外做两项检查，都在 stderr 输出：同一本书里某种语言缺了另一种语言有的规则 ID 时报一行汇总；
链接定义的目标形如规则 ID 却查不到时（多半是笔误）也报一行汇总，并按原样保留，
免得渲染出一个点开即 404 的坏链。

代码围栏内的内容原样保留，也不参与规则 ID 的收集——示例里写的 `r[xxx]` 不会变成
一条真规则（那会给出一个有锚点却页面上不存在的引用目标）。
"""

import json
import posixpath
import re
import sys

# 语言目录名，顺序即切换链接的顺序
LANGS = ("zh", "en")

# 规则 ID → 该条目所在的（书根, 语言, 章节路径）；同一本书每种语言各有一份
RULE_RE = re.compile(
    r"(?m)^[ \t]*r\[(?P<id>[a-z][a-z0-9_-]*(?:\.[a-z0-9_-]+)*)\][ \t]*\r?$"
)

# `> [!KIND]` + 其后连续的引用行
ADM_RE = re.compile(
    r"(?m)^(?P<ind>[ ]*)> \[!(?P<kind>[A-Za-z][A-Za-z0-9_.-]*)\][ \t]*\r?\n"
    r"(?P<body>(?:[ ]*>.*(?:\r?\n|$))+)"
)

# `[标签]: 目标`
LINK_DEF_RE = re.compile(
    r"(?m)^(?P<head>\[(?P<label>[^\]\n]+)\]:[ \t]*)(?P<target>[^\s]+)[ \t]*\r?$"
)

# 规则 ID 的形状：点分小写标识符
RULE_SHAPE_RE = re.compile(r"^[a-z][a-z0-9_-]*(?:\.[a-z0-9_-]+)+$")

RENDER_NOTE = (
    '<svg viewBox="0 0 16 16" width="18" height="18" aria-hidden="true">'
    '<circle cx="8" cy="8" r="6.6" fill="none" stroke="currentColor" stroke-width="1.5"/>'
    '<path d="M8 7.2v4.2M8 4.6v1.2" stroke="currentColor" stroke-width="1.6" '
    'stroke-linecap="round"/></svg>'
)

RENDER_WARNING = (
    '<svg viewBox="0 0 16 16" width="18" height="18" aria-hidden="true">'
    '<path d="M8 1.8 15 14H1z" fill="none" stroke="currentColor" stroke-width="1.4" '
    'stroke-linejoin="round"/>'
    '<path d="M8 6.2v3.6M8 11.4v1.2" stroke="currentColor" stroke-width="1.5" '
    'stroke-linecap="round"/></svg>'
)

RENDER_EXAMPLE = (
    '<svg viewBox="0 0 16 16" width="18" height="18" aria-hidden="true">'
    '<circle cx="8" cy="8" r="6.6" fill="none" stroke="currentColor" stroke-width="1.5"/>'
    '<path d="M6.6 5.6 10.8 8l-4.2 2.4z" fill="currentColor"/></svg>'
)

RENDER_INCOMPLETE = (
    '<svg viewBox="0 0 16 16" width="18" height="18" aria-hidden="true">'
    '<rect x="2.2" y="2.2" width="11.6" height="11.6" rx="2" fill="none" '
    'stroke="currentColor" stroke-width="1.4" stroke-dasharray="2.6 2"/>'
    '<path d="M5.6 5.6 10.4 10.4" stroke="currentColor" stroke-width="1.4" '
    'stroke-linecap="round"/></svg>'
)

# 该条目演进中：表盘，表示「还会变」
RENDER_EVOLVING = (
    '<svg viewBox="0 0 16 16" width="18" height="18" aria-hidden="true">'
    '<circle cx="8" cy="8" r="6.6" fill="none" stroke="currentColor" stroke-width="1.5"/>'
    '<path d="M8 4.4V8l2.6 1.6" stroke="currentColor" stroke-width="1.5" '
    'stroke-linecap="round" stroke-linejoin="round"/></svg>'
)

# 弃用的 API：垃圾桶
RENDER_DEPRECATED = (
    '<svg viewBox="0 0 16 16" width="18" height="18" aria-hidden="true">'
    '<path d="M3.4 4.8h9.2M6.6 4.8V3.4h2.8v1.4M5 4.8l.6 8.2h4.8L11 4.8" fill="none" '
    'stroke="currentColor" stroke-width="1.3" stroke-linecap="round" '
    'stroke-linejoin="round"/>'
    '<path d="M6.9 7v3.6M9.1 7v3.6" fill="none" stroke="currentColor" stroke-width="1.3" '
    'stroke-linecap="round"/></svg>'
)

# 写法 -> (CSS 类名, 标题, 图标)
ALERTS = {
    "note": ("note", "注意", RENDER_NOTE),
    "warning": ("warning", "警告", RENDER_WARNING),
    "example": ("example", "示例", RENDER_EXAMPLE),
    "incomplete": ("incomplete", "该条目不完整", RENDER_INCOMPLETE),
    "evolving": ("evolving", "该条目演进中", RENDER_EVOLVING),
    "deprecated": ("deprecated", "弃用的 API", RENDER_DEPRECATED),
}

# 版本区别块：外框里套 Before / After 两个独立小框
VERSION_ICON = (
    '<svg viewBox="0 0 16 16" width="18" height="18" aria-hidden="true">'
    '<rect x="2.5" y="2.4" width="11" height="4.4" rx="1.4" fill="none" '
    'stroke="currentColor" stroke-width="1.4"/>'
    '<rect x="2.5" y="9.2" width="11" height="4.4" rx="1.4" fill="none" '
    'stroke="currentColor" stroke-width="1.4"/></svg>'
)

# 版本号外面那圈边框由 CSS 画，正文里不再写方括号
VERSION_TITLE = {"zh": "版本差异", "en": "Version differences"}

# 两种语言各自的 Before / After 标题；解析时两种写法都认，方便互译
PART_LABELS = {"zh": ("该版本之前：", "该版本之后："), "en": ("Before Version:", "After Version:")}

PART_LABEL_RE = re.compile(
    r"^[ \t]*>[ \t]*(?:Before Version:|After Version:|该版本之前：|该版本之后：)[ \t]*\r?\n?$"
)

VERSION_KIND_RE = re.compile(r"(?i)^version-(?P<version>.+)$")

# 弃用的 API 也要在标题里写明是哪个版本弃用的：`[!DEPRECATED-1.2]`
DEPRECATED_KIND_RE = re.compile(r"(?i)^deprecated-(?P<version>.+)$")

DEPRECATED_TITLE = {"zh": "弃用的 API", "en": "Deprecated API"}

# 版本号在标题里的位置：中文「弃用的 API（自 1.2 起）」，英文「Deprecated API (since 1.2)」
DEPRECATED_VERSION_TEXT = {"zh": ("（自 ", " 起）"), "en": (" (since ", ")")}

# 提示块标题按语言给一套，正文是哪种语言就显示哪种
TITLES_EN = {
    "note": "Note",
    "warning": "Warning",
    "example": "Example",
    "incomplete": "Incomplete entry",
    "evolving": "Entry evolving",
    "deprecated": "Deprecated API",
}

LANG_LABEL = {"zh": "中文", "en": "English"}


def warn(message):
    print(f"pxc-spec: {message}", file=sys.stderr)


def split_chapter_path(path):
    """把章节路径拆成（书根, 语言, 去语言目录的相对路径）。

    `Reference/zh/storage.md` -> (`Reference`, `zh`, `storage.md`)；
    `zh/storage.md` -> (``, `zh`, `storage.md`)；`README.md` -> (``, ``, `README.md`)。

    语言目录是从左边数第一段命中 LANGS 的目录，它之前的都算书根：书根可以放在任意
    深度，语言目录一旦出现，正文就只在它下面。
    """
    parts = path.split("/")
    for index, part in enumerate(parts[:-1]):
        if part in LANGS:
            return "/".join(parts[:index]), part, "/".join(parts[index + 1 :])
    return "", "", path


def split_fences(text):
    """把正文切成 [(是否代码围栏, 片段)]，代码围栏内的内容不参与改写。"""
    segments = []
    pending = []
    fenced = []
    in_fence = False
    marker = ""

    for line in text.splitlines(keepends=True):
        stripped = line.lstrip()
        if not in_fence and (stripped.startswith("```") or stripped.startswith("~~~")):
            if pending:
                segments.append((False, "".join(pending)))
                pending = []
            in_fence = True
            marker = stripped[:3]
            fenced = [line]
            continue
        if in_fence:
            fenced.append(line)
            if stripped.startswith(marker):
                segments.append((True, "".join(fenced)))
                fenced = []
                in_fence = False
            continue
        pending.append(line)

    if fenced:
        segments.append((True, "".join(fenced)))
    if pending:
        segments.append((False, "".join(pending)))
    return segments


def non_code_text(content):
    """代码围栏以外的那部分正文；收集规则 ID 时用它，避免把示例里的
    `r[xxx]` 当成真规则登记（那会造出没有锚点的引用目标）。"""
    return "".join(chunk for is_code, chunk in split_fences(content) if not is_code)


def looks_like_rule_id(target):
    """判断链接目标是不是「规则 ID 的形状」，而不是路径或 URL。

    `.md` / `.html` 结尾、带斜杠冒号井号的都是普通链接，一律放过；
    其余形如 `storage.kinds` 的目标都是笔误，值得报出来。
    """
    if any(ch in target for ch in "/:#"):
        return False
    if target.endswith((".md", ".html")):
        return False
    return RULE_SHAPE_RE.match(target) is not None


def render_rule(match):
    """`r[storage.kinds]` -> 左边距里的规则标签。"""
    rule_id = match.group("id")
    # 每个点后面插入 <wbr>，窄栏里只在点处换行
    label = "<wbr>.".join(rule_id.split("."))
    return (
        f'<div class="rule" id="r-{rule_id}">'
        f'<a class="rule-link" href="#r-{rule_id}" title="{rule_id}">'
        f"<span>[{label}]</span></a></div>\n"
    )


def strip_blank_quote_lines(lines):
    """去掉片段首尾那些只有 `>` 的空行，免得小框里多出空白。"""

    def is_blank(line):
        return re.fullmatch(r"[ \t]*>[ \t]*\r?\n?", line) is not None

    while lines and is_blank(lines[0]):
        lines.pop(0)
    while lines and is_blank(lines[-1]):
        lines.pop()
    return lines


def render_version(indent, version, body, lang):
    """`> [!VERSION-1.0]` -> 外框 + Before / After 两个独立小框。"""
    title = VERSION_TITLE.get(lang, VERSION_TITLE["en"])
    before, after = PART_LABELS.get(lang, PART_LABELS["en"])

    parts = []
    current = None
    for line in body.splitlines(keepends=True):
        if PART_LABEL_RE.match(line):
            is_before = ("Before" in line) or ("之前" in line)
            current = [before if is_before else after, []]
            parts.append(current)
        elif current is not None:
            current[1].append(line)

    head = (
        f'{indent}<div class="alert alert-version">\n'
        f"{indent}\n"
        f'{indent}> <p class="alert-title">{VERSION_ICON}'
        f'<span class="alert-version-tag">{version}</span>{title}</p>\n'
        f"{indent}>\n"
    )
    tail = f"{indent}\n{indent}</div>\n"

    if len(parts) < 2:
        warn(
            f"版本块 [!VERSION-{version}] 里没找到 Before / After 标记"
            f"（{before} / {after}），已按普通提示块渲染"
        )
        return head + body + tail

    out = [head]
    for label, content in parts:
        content = strip_blank_quote_lines(content)
        out.append(f'{indent}> <div class="alert-part">\n')
        out.append(f"{indent}>\n")
        out.append(f'{indent}> <p class="alert-part-title">{label}</p>\n')
        out.append(f"{indent}>\n")
        if content:
            text = "".join(content)
            if not text.endswith("\n"):
                text += "\n"
            out.append(text)
            out.append(f"{indent}>\n")
        out.append(f"{indent}> </div>\n")
        out.append(f"{indent}>\n")
    out.append(tail)
    return "".join(out)


def render_deprecated(indent, version, body, lang):
    """`> [!DEPRECATED-1.2]` -> 标题里带「自 1.2 起」的弃用块。

    版本号画法沿用版本区别块那圈圆角边框（`.alert-version-tag`），
    因为这个块与版本区别块表达的是同一件事：这条内容属于哪个版本之后。
    """
    title = DEPRECATED_TITLE.get(lang, DEPRECATED_TITLE["en"])
    prefix, suffix = DEPRECATED_VERSION_TEXT.get(lang, DEPRECATED_VERSION_TEXT["en"])
    # 标题文字与版本号包在同一个 span 里：`.alert-title` 是 flex 容器，
    # 裸文本节点会各自成为 flex 项，边界上的空格会被吃掉，「API (since…」
    # 就会粘成「API(since…」。
    return (
        f'{indent}<div class="alert alert-deprecated">\n'
        f"{indent}\n"
        f'{indent}> <p class="alert-title">{RENDER_DEPRECATED}'
        f'<span class="alert-title-text">{title}{prefix}'
        f'<span class="alert-version-tag">{version}</span>{suffix}</span></p>\n'
        f"{indent}\n"
        f"{body}"
        f"{indent}\n"
        f'{indent}</div>\n'
    )


def render_alert(match, lang):
    """`> [!KIND]` 引用块 -> `<div class="alert alert-kind">`。

    `[!VERSION-x.y]` 与 `[!DEPRECATED-x.y]` 的标题要带版本号，结构不一样，
    分别走 render_version / render_deprecated。
    """
    raw_kind = match.group("kind")
    version_match = VERSION_KIND_RE.match(raw_kind)
    if version_match:
        return render_version(
            match.group("ind"), version_match.group("version"), match.group("body"), lang
        )

    deprecated_match = DEPRECATED_KIND_RE.match(raw_kind)
    if deprecated_match:
        return render_deprecated(
            match.group("ind"), deprecated_match.group("version"), match.group("body"), lang
        )

    kind = raw_kind.lower()
    if kind == "deprecated":
        warn("提示块 [!DEPRECATED] 没写版本号，标题不带版本，应写成 [!DEPRECATED-1.2]")
    if kind not in ALERTS:
        warn(f"未知的提示块类型 [!{raw_kind}]，已原样保留")
        return match.group(0)

    css_class, title, icon = ALERTS[kind]
    if lang == "en":
        title = TITLES_EN[kind]
    indent = match.group("ind")
    body = match.group("body")
    return (
        f'{indent}<div class="alert alert-{css_class}">\n'
        f"{indent}\n"
        f'{indent}> <p class="alert-title">{icon}{title}</p>\n'
        f"{indent}>\n"
        f"{body}"
        f"{indent}\n"
        f'{indent}</div>\n'
    )


def pick_owner(target, chapter_path, rule_owner):
    """同一个规则 ID 有多份时，优先取本语言那一份，其次取同一本书里的一份。

    规则 ID 只在书内唯一，所以不跨书解析：跨书取到的那份是另一本书的同名规则，
    不是同一条。
    """
    owners = rule_owner.get(target)
    if not owners:
        return None
    book, lang, _ = split_chapter_path(chapter_path)
    same_lang = [
        path
        for owner_book, owner_lang, path in owners
        if (owner_book, owner_lang) == (book, lang)
    ]
    if same_lang:
        return same_lang[0]
    same_book = [path for owner_book, _, path in owners if owner_book == book]
    return (same_book or [None])[0]


def render_link_def(match, chapter_path, rule_owner, missing):
    """`[标签]: storage.kinds` -> `[标签]: storage.html#r-storage.kinds`。"""
    target = match.group("target")
    owner = pick_owner(target, chapter_path, rule_owner)
    if owner is None:
        # 目标像规则 ID 却查不到，说明是笔误；记下来统一报一行。
        # 普通路径与 URL 留原样，由 mdBook 自己处理。
        if looks_like_rule_id(target):
            missing.setdefault(target, set()).add(chapter_path)
        return match.group(0)

    head = match.group("head")
    if owner == chapter_path:
        return f"{head}#r-{target}"
    here = posixpath.dirname(chapter_path) or "."
    # 这里保留 .md，mdBook 渲染时会把它改写成 .html
    return f"{head}{posixpath.relpath(owner, here)}#r-{target}"


def render_lang_switch(chapter_path, pages):
    """注入「中文 / English」切换链接；没有配对页时整块不输出。

    容器上的 `data-lang` 给 `theme/cjk-search.js` 用：搜索结果要不要按同语言加权
    由它判断。路径怎么切只有这里知道，脚本不自己再猜一遍。
    """
    book, lang, rest = split_chapter_path(chapter_path)
    if not lang:
        return ""

    links = []
    for other in LANGS:
        target = pages.get((book, other, rest))
        if other == lang:
            links.append(f"<span>{LANG_LABEL[other]}</span>")
        elif target is not None:
            href = posixpath.relpath(target, posixpath.dirname(chapter_path) or ".")
            links.append(f'<a href="{href[:-3]}.html">{LANG_LABEL[other]}</a>')
    if len(links) < 2:
        return ""
    return f'<div class="lang-switch" data-lang="{lang}">{"".join(links)}</div>\n\n'


def transform(content, chapter_path, rule_owner, pages, missing):
    _, lang, _ = split_chapter_path(chapter_path)
    out = [render_lang_switch(chapter_path, pages)]
    for is_code, chunk in split_fences(content):
        if is_code:
            out.append(chunk)
            continue
        chunk = RULE_RE.sub(render_rule, chunk)
        chunk = ADM_RE.sub(lambda m: render_alert(m, lang), chunk)
        chunk = LINK_DEF_RE.sub(
            lambda m: render_link_def(m, chapter_path, rule_owner, missing), chunk
        )
        out.append(chunk)
    return "".join(out)


def walk(items):
    """按顺序遍历 book 里所有章节（含子章节）。"""
    for item in items:
        chapter = item.get("Chapter")
        if chapter is None:
            continue
        yield chapter
        yield from walk(chapter.get("sub_items") or [])


def report_missing_translations(ids_by_lang):
    """同一本书里某种语言缺了另一种语言有的规则 ID 时，报一行汇总。

    `ids_by_lang` 的键是（书根, 语言）：不同书之间不比对，每本书各写各的规则。
    """
    for book in sorted({book for book, _ in ids_by_lang}):
        for lang in LANGS:
            ids = ids_by_lang.get((book, lang))
            if ids is None:
                continue
            others = set()
            for (other_book, other_lang), other_ids in ids_by_lang.items():
                if other_book == book and other_lang != lang:
                    others |= set(other_ids)
            missing = sorted(others - ids)
            if missing:
                sample = "、".join(missing[:6]) + ("…" if len(missing) > 6 else "")
                where = posixpath.join(book, lang) if book else lang
                warn(f"{where} 缺少 {len(missing)} 条别处已有的规则 ID：{sample}")


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "supports":
        renderer = sys.argv[2] if len(sys.argv) > 2 else ""
        return 0 if renderer == "html" else 1

    # mdBook 送进来的是 UTF-8 字节流；不显式指定编码时 Python 按 locale 解码，
    # 在非 UTF-8 区域（例如 cp936 的 Windows）上含中文的 payload 会直接解码失败。
    for stream in (sys.stdin, sys.stdout):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8")

    # mdBook 0.5 送进来的是一对 (ctx, book)；0.4 是 {"book": ...}。
    # 两者都收，输出统一用 0.5 的 Book 形状。
    payload = json.load(sys.stdin)
    book = payload[1] if isinstance(payload, list) else payload["book"]
    items = book.get("items") if "items" in book else book["sections"]

    chapters = [c for c in walk(items) if c.get("path")]

    # 第一遍：收集规则 ID（按「书 + 语言」分组）与「书 + 语言 + 去语言相对路径」的页面对照表
    rule_owner = {}
    ids_by_lang = {}
    pages = {}
    for chapter in chapters:
        path = chapter["path"]
        book, lang, rest = split_chapter_path(path)
        if lang:
            pages[(book, lang, rest)] = path
        # 只看围栏外的正文：示例里写的 `r[xxx]` 不是真规则，登记了会造出死锚点
        for match in RULE_RE.finditer(non_code_text(chapter.get("content") or "")):
            rule_id = match.group("id")
            owners = rule_owner.setdefault(rule_id, [])
            # 同一本书、同一语言里再出现一次才是真重复；跨语言、跨书都是正常的
            same_lang = [p for b, l, p in owners if (b, l) == (book, lang)]
            if same_lang:
                warn(f"规则 ID 重复：[{rule_id}] 在 {path} 与 {same_lang[0]}")
            owners.append((book, lang, path))
            if lang:
                ids_by_lang.setdefault((book, lang), set()).add(rule_id)

    # 第二遍：改写正文
    missing = {}
    for chapter in chapters:
        chapter["content"] = transform(
            chapter.get("content") or "", chapter["path"], rule_owner, pages, missing
        )

    if missing:
        sample = "、".join(sorted(missing)[:6]) + ("…" if len(missing) > 6 else "")
        warn(f"引用了不存在的规则 ID（{len(missing)} 个，已原样保留）：{sample}")

    report_missing_translations(ids_by_lang)
    json.dump({"items": items}, sys.stdout)
    return 0


if __name__ == "__main__":
    sys.exit(main())
