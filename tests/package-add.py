"""Exercise norn add with local Git releases and the compiled package loader."""

import hashlib
import os
import runpy
from pathlib import Path
import subprocess
import sys
import tempfile
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[1]
ENV = {key: value for key, value in os.environ.items() if not key.startswith("GIT_")}
ENV.update(GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_GLOBAL=os.devnull,
           GIT_AUTHOR_NAME="Norn Test", GIT_AUTHOR_EMAIL="norn-test@example.invalid",
           GIT_COMMITTER_NAME="Norn Test", GIT_COMMITTER_EMAIL="norn-test@example.invalid")


def run(directory, *command, expect=None):
    result = subprocess.run(list(map(str, command)), cwd=directory, env=ENV,
                            check=False, capture_output=True, text=True)
    if expect is not None:
        assert result.returncode != 0 and expect in result.stderr, result
    else:
        assert result.returncode == 0, result
    return result.stdout


def package(root, name, manifest, module):
    repository = root / name
    source = repository / "libraries" / "core" / "src" / "modules"
    source.mkdir(parents=True)
    (repository / "norn.project").write_text(manifest)
    (source / "main.norn").write_text(module)
    run(repository, "git", "init", "-q")
    run(repository, "git", "add", ".")
    run(repository, "git", "commit", "-qm", "Package release")
    run(repository, "git", "tag", "v1.0.0")
    return repository


def snapshot(root):
    return {str(path.relative_to(root)): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in root.rglob("*") if path.is_file()}


def check_publication_rollback(project, standard):
    sys.path.insert(0, str(ROOT / "tools"))
    command = runpy.run_path(str(ROOT / "tools" / "norn"))
    replace = os.replace

    def fail_lock_write(source, destination):
        if Path(destination).name == "norn.lock":
            raise OSError("injected lockfile write failure")
        return replace(source, destination)

    previous = snapshot(project)
    with patch("os.replace", side_effect=fail_lock_write):
        try:
            command["add"]("standard:json", str(standard), "1.0.0")
        except OSError as error:
            assert str(error) == "injected lockfile write failure", error
        else:
            raise AssertionError("expected publication to fail")
    assert snapshot(project) == previous
    assert sorted(path.name for path in project.iterdir()) == ["norn.project", "src"]


def check(root, bin_dir):
    upstream = root / "upstream"
    codec = package(upstream, "codec",
                    "(package codec (version \"1.0.0\"))\n",
                    "(export bump)\n(defun bump (x) (+ x 1))\n")
    standard = package(upstream, "standard", f'''
(package standard
  (version "1.0.0")
  (dependencies (codec :version "1.0.0" :source (git "{codec}")))
  (public-modules (json (core main))))
''', '''
(import (codec core main) :only (bump))
(export encode)
(defun encode (x) (bump x))
''')
    project = root / "app"
    source = project / "src"
    source.mkdir(parents=True)
    manifest = project / "norn.project"
    manifest.write_text("(project app ; preserve this comment\n)\n")
    main = source / "main.norn"
    main.write_text("(import standard:json :as json)\n(prin1 (json:encode 41))\n(terpri)\n")
    add = (bin_dir / "norn", "add")
    options = ("--source", standard, "--version", "1.0.0")

    saved_directory = Path.cwd()
    try:
        os.chdir(source)
        check_publication_rollback(project, standard)
    finally:
        os.chdir(saved_directory)

    previous = snapshot(project)
    run(source, *add, "standard:missing", *options, expect="does not publish missing")
    assert snapshot(project) == previous
    assert sorted(path.name for path in project.iterdir()) == ["norn.project", "src"]

    run(source, *add, "standard:json", expect="no registry configured")
    run(source, *add, "standard:json", "--source", standard, expect="must be used together")
    assert snapshot(project) == previous

    manifest.write_text('(project app ; preserve this comment\n  (registry "../registry.norn"))\n')
    registry = root / "registry.norn"
    registry.write_text("""
(registry (format 1)
  (packages
    (standard :version "1.0.0" :source (git "upstream/standard"))))
""")
    run(source, *add, "missing:main", expect="registry does not list missing")
    assert not (project / "packages").exists()
    run(source, *add, "standard:missing", expect="does not publish missing")
    assert not (project / "norn.lock").exists()
    assert run(source, *add, "standard:json") == "(import standard:json :as json)\n"
    assert "; preserve this comment" in manifest.read_text()
    assert "codec" not in manifest.read_text()
    assert (project / "packages" / "codec" / "norn.project").is_file()
    lock = (project / "norn.lock").read_text()
    revision = run(standard, "git", "rev-parse", "HEAD").strip()
    assert revision in lock and ":dependencies (codec)" in lock, lock
    assert snapshot(project)["src/main.norn"] == previous["src/main.norn"]

    # The original pin remains valid if a publisher moves the version tag.
    run(standard, "git", "commit", "--allow-empty", "-qm", "Move tag")
    run(standard, "git", "tag", "-f", "v1.0.0")
    installed = snapshot(project)
    registry.write_text(registry.read_text().replace('"1.0.0"', '"2.0.0"'))
    assert run(source, *add, "standard:json") == "(import standard:json :as json)\n"
    assert run(source, *add, "standard:json", *options) == "(import standard:json :as json)\n"
    assert snapshot(project) == installed

    broken = package(upstream, "broken", '''
(package broken
  (version "1.0.0")
  (dependencies (codec :version "2.0.0" :source (git "https://example.invalid/codec.git")))
  (public-modules (main (core main))))
''', "(export value)\n(defun value () 0)\n")
    run(source, *add, "broken:main", "--source", broken, "--version", "1.0.0",
        expect="conflicting requirements for codec")
    assert snapshot(project) == installed

    upstream.rename(root / "upstream-unavailable")
    registry.unlink()
    assert run(source, *add, "standard:json") == "(import standard:json :as json)\n"
    assert snapshot(project) == installed
    run(root, bin_dir / "nornc", main, "-o", project / "app")
    assert run(root, project / "app") == "42\n"


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory).resolve()
        stage = root / "staging root"
        stage.mkdir()
        prefix = "/usr/local"
        run(ROOT, "sh", "tools/install.sh", prefix, stage)
        run(ROOT, "sh", "tools/install.sh", prefix, stage)
        installed = root / "relocated tools"
        (stage / prefix.lstrip("/")).rename(installed)
        bin_dir = installed / "bin"
        version = run(root, ROOT / "nornc", "--version")
        for command in ("norn", "nornc"):
            for flag in ("--version", "-v"):
                assert run(root, bin_dir / command, flag) == version
        help_text = run(root, bin_dir / "norn")
        assert help_text == run(root, bin_dir / "norn", "--help")
        assert help_text == run(root, bin_dir / "norn", "help")
        assert "add" in help_text and version.strip() in help_text
        check(root, bin_dir)
    print("norn add resolved the local registry, preserved pins, and built offline.")
