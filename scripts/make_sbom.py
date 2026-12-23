#!/usr/bin/env python3
"""Writes an SPDX 2.3 SBOM for a covarray release to stdout.

    scripts/make_sbom.py VERSION VCPKG_SHARE_DIR

VCPKG_SHARE_DIR is the build's vcpkg_installed/<triplet>/share, where vcpkg
leaves an SPDX file for each package it installed. Only the packages that end
up in the release binaries are listed, so not GoogleTest.
"""

import json
import sys
import uuid
from datetime import UTC, datetime
from pathlib import Path

LINKED_PACKAGES = ["nlohmann-json"]
REPOSITORY = "https://github.com/idelfonso/covarray"


def package(
    spdx_id: str, name: str, version: str, license_id: str, location: str
) -> dict:
    return {
        "SPDXID": spdx_id,
        "name": name,
        "versionInfo": version,
        "licenseConcluded": license_id,
        "licenseDeclared": license_id,
        "copyrightText": "NOASSERTION",
        "downloadLocation": location,
        "filesAnalyzed": False,
    }


def main() -> None:
    version, share = sys.argv[1], Path(sys.argv[2])
    location = f"git+{REPOSITORY}@v{version}"
    packages = [
        package("SPDXRef-covarray", "covarray", version, "Apache-2.0", location)
    ]
    relationships = [("SPDXRef-DOCUMENT", "DESCRIBES", "SPDXRef-covarray")]
    for name in LINKED_PACKAGES:
        spdx = json.loads((share / name / "vcpkg.spdx.json").read_text())
        port = next(p for p in spdx["packages"] if p["SPDXID"] == "SPDXRef-port")
        source = next(
            p for p in spdx["packages"] if p["SPDXID"] == "SPDXRef-resource-0"
        )
        spdx_id = f"SPDXRef-{name}"
        # vcpkg appends "#N" for its Nth packaging of the same version.
        upstream_version = port["versionInfo"].split("#")[0]
        packages.append(
            package(
                spdx_id,
                name,
                upstream_version,
                port["licenseConcluded"],
                source["downloadLocation"],
            )
        )
        relationships.append(("SPDXRef-covarray", "DEPENDS_ON", spdx_id))

    document = {
        "spdxVersion": "SPDX-2.3",
        "dataLicense": "CC0-1.0",
        "SPDXID": "SPDXRef-DOCUMENT",
        "name": f"covarray-{version}",
        "documentNamespace": f"{REPOSITORY}/sbom/{version}/{uuid.uuid4()}",
        "creationInfo": {
            "created": datetime.now(UTC).strftime("%Y-%m-%dT%H:%M:%SZ"),
            "creators": ["Tool: covarray-make_sbom.py"],
        },
        "packages": packages,
        "relationships": [
            {"spdxElementId": a, "relationshipType": kind, "relatedSpdxElement": b}
            for a, kind, b in relationships
        ],
    }
    json.dump(document, sys.stdout, indent=2)
    print()


if __name__ == "__main__":
    main()
