# Builds the toolchain image and the edge image in one buildx invocation (run from the repository root):
#
#   docker buildx bake -f cpp/docker/docker-bake.hcl edge            # local image sentinel-edge:local
#   docker buildx bake -f cpp/docker/docker-bake.hcl dev             # the dev / CI toolchain image
#
# The edge image's build stage (FROM sentinel-cpp-dev) is satisfied by the "dev" target directly, so no
# pre-built local image is needed. CI overrides tags / cache / labels with docker/bake-action.

variable "EDGE_IMAGE" {
  default = "sentinel-edge"
}
# Comma-separated full image references; overrides EDGE_IMAGE:VERSION (CI: the release tag + latest).
variable "EDGE_TAGS" {
  default = ""
}
variable "VERSION" {
  default = "local"
}
variable "REVISION" {
  default = "unknown"
}
# Optional Ubuntu mirror for the apt steps (CI: http://azure.archive.ubuntu.com/ubuntu/). Empty = default.
variable "UBUNTU_MIRROR" {
  default = ""
}

group "default" {
  targets = ["edge"]
}

target "dev" {
  context    = "cpp"
  dockerfile = "docker/Dockerfile.dev"
  tags       = ["sentinel-cpp-dev:latest"]
  args = {
    UBUNTU_MIRROR = UBUNTU_MIRROR
  }
  platforms  = ["linux/amd64"]
}

target "edge" {
  context    = "cpp"
  dockerfile = "docker/Dockerfile.edge"
  contexts = {
    sentinel-cpp-dev = "target:dev"
  }
  args = {
    VERSION       = VERSION
    REVISION      = REVISION
    UBUNTU_MIRROR = UBUNTU_MIRROR
  }
  tags      = EDGE_TAGS != "" ? split(",", EDGE_TAGS) : ["${EDGE_IMAGE}:${VERSION}"]
  platforms = ["linux/amd64"]
}
