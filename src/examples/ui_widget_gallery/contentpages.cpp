#include "contentpages.hpp"
#include "gallery.hpp"
#include <eepp/ui/uimarkdownview.hpp>
#include <eepp/ui/uiwidget.hpp>

namespace {

// Markdown is whitespace sensitive, so it is kept unindented instead of inline in the layout.
constexpr std::string_view MarkdownSample = R"markdown(# MarkdownView

MarkdownView renders **CommonMark** through the HTML compatibility layer, with *emphasis*,
`inline code`, [links](https://github.com/SpartanJ/eepp) and more.

## Lists

1. Ordered items
2. With **nested** content
   - Unordered
   - Lists

- [x] Task lists
- [ ] Unchecked task

## Code

```cpp
UIApplication app( { 1280, 800, "Hello" } );
return app.run();
```

> Block quotes are supported as well.

| Widget | Purpose |
| --- | --- |
| MarkdownView | Renders Markdown |
| WebView | Renders HTML documents |
)markdown";

std::vector<GalleryPage> contentPages() {
	return {
		{ "RichText",
		  "Text with inline styled spans (TextSpan), mixing fonts, colors and decorations in one "
		  "paragraph.",
		  R"xml(
			<vbox layout_width="match_parent">
				<RichText layout_width="match_parent" font-size="14dp">This paragraph is a <span font-style="bold">RichText</span> with <span color="#3daee9">colored</span>, <span font-style="italic">italic</span>, <span text-decoration="underline">underlined</span> and <span font-family="monospace">monospace</span> spans. Long paragraphs wrap at the width of the widget, keeping every span in the same text flow.</RichText>
				<RichText layout_width="match_parent" margin-top="12dp">HTML style tags also work: <b>bold</b>, <i>italic</i>, <u>underline</u>, <s>strikethrough</s>, <code>code</code>, <mark>marked</mark>, H<sub>2</sub>O and x<sup>2</sup>.</RichText>
			</vbox>
		  )xml",
		  {} },
		{ "MarkdownView", "Renders Markdown. This one scrolls (ScrollableMarkdownView).",
		  R"xml(
			<ScrollableMarkdownView id="markdown" layout_width="match_parent" layout_height="match_parent" />
		  )xml",
		  []( UIWidget* preview, Gallery& ) {
			  preview->find<UIScrollableMarkdownView>( "markdown" )
				  ->getMarkdownView()
				  ->loadFromString( MarkdownSample );
		  } },
		{ "HTML document",
		  "A WebView hosting an HTML document: headings, lists, tables, details and quotes, laid "
		  "out by the HTML compatibility layer.",
		  R"xml(
			<WebView layout_width="match_parent" layout_height="match_parent">
				<html><body>
					<h1>Heading 1</h1>
					<h2>Heading 2</h2>
					<h3>Heading 3</h3>
					<p>A paragraph with <a href="https://github.com/SpartanJ/eepp">a link</a>, <strong>strong</strong>, <em>emphasis</em> and <code>code</code>.</p>
					<ul><li>Unordered item</li><li>Another item</li></ul>
					<ol><li>Ordered item</li><li>Another item</li></ol>
					<dl><dt>Term</dt><dd>Its definition</dd></dl>
					<table border="1" cellpadding="4">
						<thead><tr><th>Element</th><th>Supported</th></tr></thead>
						<tbody><tr><td>table</td><td>Yes</td></tr><tr><td>details</td><td>Yes</td></tr></tbody>
					</table>
					<details><summary>Details and summary</summary><p>Hidden content shown when expanded.</p></details>
					<blockquote>A block quote.</blockquote>
					<hr/>
					<pre>Preformatted
	text keeps its   spacing</pre>
				</body></html>
			</WebView>
		  )xml",
		  {} },
		{ "HTML form",
		  "HTML form controls. Each input type is backed by a native eepp widget: date inputs use "
		  "DatePicker, number inputs use SpinBox, and so on.",
		  R"xml(
			<WebView layout_width="match_parent" layout_height="match_parent">
				<html><body>
					<form>
						<p><label>Text <input type="text" placeholder="Your name"/></label></p>
						<p><label>Password <input type="password" value="secret"/></label></p>
						<p><label>Number <input type="number" value="42"/></label></p>
						<p><label>Date <input type="date" value="2026-12-02"/></label></p>
						<p><label>Time <input type="time" value="18:45"/></label></p>
						<p><label>Date and time <input type="datetime-local" value="2026-12-02T18:45"/></label></p>
						<p><input type="checkbox" id="agree" checked="checked"/><label for="agree">Checkbox</label></p>
						<p><input type="radio" name="size" id="small"/><label for="small">Small</label> <input type="radio" name="size" id="large" checked="checked"/><label for="large">Large</label></p>
						<p><textarea rows="3" cols="40">A textarea</textarea></p>
						<p><input type="button" value="Button"/> <input type="reset" value="Reset"/> <button>Button element</button></p>
					</form>
				</body></html>
			</WebView>
		  )xml",
		  {} },
	};
}

} // namespace

void ContentPages::add( Gallery& gallery ) {
	gallery.addCategory( "Rich content", contentPages() );
}
