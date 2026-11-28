package widescreen

import "embed"

//go:embed patches/cq1-81338-linux/manifest patches/cq1-81338-linux/changes.tsv
var Patches embed.FS

var PatchDirs = []string{"patches/cq1-81338-linux"}
