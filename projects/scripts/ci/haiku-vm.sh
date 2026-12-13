#!/bin/bash
# Use the SSH alias created by vmactions/haiku-vm with sync disabled.
set -euo pipefail
cd "$GITHUB_WORKSPACE"
ci=projects/scripts/ci
metrics=.ci-metrics
# Match the VM action's normal checkout layout to retain compiler keys and debug paths.
repository=${GITHUB_REPOSITORY##*/}
guest_workspace="\$HOME/work/$repository/$repository"
ssh_vm=(ssh -o BatchMode=yes -o Compression=no -o ConnectTimeout=15
	-o ServerAliveInterval=15 -o ServerAliveCountMax=4 haiku)
time_step=(bash "$ci/time.sh")
mkdir -p "$metrics" build-logs

report_size() {
	local bytes
	bytes=$(wc -c < "$2")
	printf '%s\t%s\n' "$1" "${bytes//[[:space:]]/}" >> "$metrics/sizes.tsv"
}

case "$1" in
	upload)
		staging=$(mktemp -d "$RUNNER_TEMP/haiku-upload.XXXXXX")
		trap 'rm -rf "$staging"' EXIT
		git ls-files --recurse-submodules -z > "$staging/tracked"
		# Skip Git metadata, the Actions runner and any generated files.
		"${time_step[@]}" "VM source compression" tar -I 'gzip -1' -cf "$staging/source.tar.gz" --null -T "$staging/tracked"
		report_size "VM source upload" "$staging/source.tar.gz"
		"${time_step[@]}" "VM source upload" "${ssh_vm[@]}" "mkdir -p \"$guest_workspace\" &&
			cat > \"$guest_workspace/source.tar.gz\"" < "$staging/source.tar.gz"
		if [[ -d "$CCACHE_DIR" ]]; then
			# ccache already compresses compiler results. Store them in tar without recompressing.
			"${time_step[@]}" "VM compiler cache packing" tar -cf "$staging/cache.tar" -C "$CCACHE_DIR" .
			report_size "VM compiler cache upload" "$staging/cache.tar"
			"${time_step[@]}" "VM compiler cache upload" "${ssh_vm[@]}" \
				"cat > \"$guest_workspace/cache.tar\"" < "$staging/cache.tar"
		fi
		;;
	build)
		# Tee on the host so errors stay available even if the guest loses connectivity.
		args=$(printf '%q ' "$2" "$3" "$CCACHE_MAXSIZE")
		"${ssh_vm[@]}" "cd \"$guest_workspace\" && bash -s -- $args" \
			< "$ci/haiku-build.sh" 2>&1 | tee build-logs/haiku.log
		;;
	download)
		staging=$(mktemp -d "$RUNNER_TEMP/haiku-download.XXXXXX")
		trap 'rm -rf "$staging"' EXIT
		case "$2" in
			sdk) package='projects/haiku/sdk/eepp-sdk-haiku-x86_64-*.tar.gz' ;;
			nightly) package='projects/haiku/ecode/ecode-haiku-*-x86_64.tar.gz' ;;
			*) exit 2 ;;
		esac
		# A failed build can still provide stats and partial timings.
		"${time_step[@]}" "VM results download" "${ssh_vm[@]}" "cd \"$guest_workspace\" && {
			mkdir -p .ci-metrics
			set -- .ci-metrics
			for archive in $package; do [ ! -f \"\$archive\" ] || set -- \"\$@\" \"\$archive\"; done
			tar -cf - \"\$@\"
		}" > "$staging/results.tar"
		report_size "VM results download" "$staging/results.tar"
		"${time_step[@]}" "VM results extraction" tar -xf "$staging/results.tar" -C "$staging"
		for file in "$staging"/.ci-metrics/*; do
			[[ ! -f "$file" ]] || cat "$file" >> "$metrics/${file##*/}"
		done
		if [[ -d "$staging/projects" ]]; then
			cp -a "$staging/projects/." projects/
		fi
		if [[ "$3" == true ]] && bash "$ci/ccache-has-results.sh" "$metrics/ccache-stats.tsv"; then
			# Stream the archive in one transfer. Stage the extraction before replacing the host cache.
			mkdir "$staging/ccache"
			if "${time_step[@]}" "VM compiler cache download (including guest tar packing)" "${ssh_vm[@]}" \
				"tar -cf - -C \"$guest_workspace/.ci-cache/ccache\" ." > "$staging/cache.tar" &&
				"${time_step[@]}" "VM compiler cache extraction on host" tar -xf "$staging/cache.tar" -C "$staging/ccache" &&
				mkdir -p "$(dirname "$CCACHE_DIR")" && rm -rf "$CCACHE_DIR" && mv "$staging/ccache" "$CCACHE_DIR"; then
				report_size "VM compiler cache download" "$staging/cache.tar"
			else
				echo '::warning::Could not retrieve the Haiku compiler cache.'
				echo 'EEPP_VM_CACHE_DOWNLOAD_FAILED=true' >> "$GITHUB_ENV"
			fi
		fi
		;;
	*) exit 2 ;;
esac
