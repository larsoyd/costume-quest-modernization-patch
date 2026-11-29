package cqpatch

import "embed"

//go:embed patches/cq1-81338-linux/manifest patches/cq1-81338-linux/changes.tsv
//go:embed patches/cq1-81338-windows/manifest patches/cq1-81338-windows/changes.tsv
//go:embed patches/cq2-444696-linux/manifest patches/cq2-444696-linux/changes.tsv
var Patches embed.FS

var PatchDirs = []string{"patches/cq1-81338-linux", "patches/cq1-81338-windows", "patches/cq2-444696-linux"}
