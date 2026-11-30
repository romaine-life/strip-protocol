package records

// Level is a process's integrity level, its mandatory label's RID (winnt.h). On Windows a
// Claude session and everything it runs are Low; Nelson's own processes are Medium.
type Level uint32

const (
	LevelLow    Level = 0x1000
	LevelMedium Level = 0x2000
)

// OwnLevel is this process's integrity level, Medium where there are none.
func OwnLevel() Level { return ownLevel() }
