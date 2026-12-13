# Input sorted by phase and start time. The union of intervals within each phase
# is its wall time. Compilation and linking can also overlap with one another.
function report() {
	if (count > 0)
		printf "| %s | %d | %.2f | %.2f |\n", phase, count, cumulative, wall
}

$2 > 0 && $3 >= $2 {
	start = $2 + 0
	end = $3 + 0
	if ($1 != phase) {
		report()
		phase = $1
		count = cumulative = wall = last_end = 0
	}
	count++
	cumulative += end - start
	if (end > last_end) {
		wall += end - (start > last_end ? start : last_end)
		last_end = end
	}
}

END { report() }
