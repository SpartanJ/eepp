R"xml(
<vbox lw="mp" lh="mp">
	<hbox id="manual-toolbar" lw="mp" lh="wc" layout_margin="5dp 8dp">
		<PushButton id="manual-back" lw="wc" lh="wc" layout_margin_right="4dp"
			text="@string(manual_back, Back)" tooltip="@string(manual_back, Back)"
			icon="icon(arrow-left-s, 22dp)" text-as-fallback="true" />
		<PushButton id="manual-forward" lw="wc" lh="wc" layout_margin_right="4dp"
			text="@string(manual_forward, Forward)" tooltip="@string(manual_forward, Forward)"
			icon="icon(arrow-right-s, 22dp)" text-as-fallback="true" />
		<PushButton id="manual-home" lw="wc" lh="wc" layout_margin_right="4dp"
			text="@string(manual_index, Manual Index)" tooltip="@string(manual_index, Manual Index)"
			icon="icon(list-view, 17dp)" text-as-fallback="true" />
		<PushButton id="manual-toggle-source" lw="wc" lh="wc" layout_margin_right="4dp" />
	</hbox>
	<TextView id="manual-notice" lw="mp" lh="wc" />
	<webview id="manual-rendered" lw="mp" lh="0dp" layout_weight="1" />
	<vbox id="manual-source-host" lw="mp" lh="0dp" layout_weight="1" />
</vbox>
)xml"
