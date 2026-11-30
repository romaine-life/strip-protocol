package records

// Timings hold how long each repo's checks and PRs took, so the panel can say what's
// usual. WholePR is the name a whole PR's time goes under, opened to merged.
const (
	WholePR = ""
	// The stages' times go under these names, beside the checks'.
	StageCI      = "@ci"
	StageRelease = "@release"
	StageTotal   = "@ci-to-release"
)

// Timing is one finished thing's time. Source says which run it was, so reading the
// same PR again counts once: a head for a check, a PR for a whole PR.
type Timing struct {
	Repo, Name, Source string
	Seconds, At        int64
}

// Finished is the times a read of n adds: each check that passed on its head, and the
// whole PR once it merged with every check through. A failed or cancelled check stopped
// early and a skipped one took no time, so neither says how long it takes, and a PR
// merged with its checks unfinished says nothing of how long the process takes.
func Finished(n Note) []Timing {
	var times []Timing
	through := len(n.Checks) > 0
	for _, c := range n.Checks {
		switch c.State {
		case CheckPassed, CheckWarning:
			if c.Took > 0 {
				times = append(times, Timing{n.Repo, c.Name, n.Head, c.Took, max(n.Merged, n.Updated)})
			}
		case CheckSkipped:
		default:
			through = false
		}
	}
	if n.State == "merged" && through && n.Opened > 0 && n.Merged > n.Opened {
		times = append(times, Timing{n.Repo, WholePR, n.Ref(), n.Merged - n.Opened, n.Merged})
	}
	if through && n.CIStarted > 0 && n.CIFinished > n.CIStarted {
		times = append(times, Timing{n.Repo, StageCI, n.Head, n.CIFinished - n.CIStarted, n.CIFinished})
	}
	if n.Release == CheckPassed && n.ReleaseStarted > 0 && n.Released > n.ReleaseStarted {
		source := n.Ref()
		times = append(times, Timing{n.Repo, StageRelease, source, n.Released - n.ReleaseStarted, n.Released})
		if through && n.CIStarted > 0 && n.Released > n.CIStarted {
			times = append(times, Timing{n.Repo, StageTotal, source, n.Released - n.CIStarted, n.Released})
		}
	}
	return times
}
