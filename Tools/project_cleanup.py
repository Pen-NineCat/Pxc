# SPDX-License-Identifier: Apache-2.0
# Copyright(c) 2026-Present Pen-NineCat(PenNineCat)
# https://github.com/Pen-NineCat

"""Remove the Done items from the "Pxc Code Review" project once they are old enough.
The project is a queue of open review work: an item whose status is Done has been reviewed or
closed. It stays on the board for a grace period, so a maintainer can still see what was finished
recently, and is removed afterwards. Only the project item is deleted -- the issue or pull request
behind it keeps existing, and adding the item back later starts from no status.

Only an issue or pull request of this repository is a candidate. A person or a Projects
automation can put another repository's item on the board, and removing what the review flow
never added is not reversible; those items are counted in the log and left alone.

The age of the status is the `updatedAt` of the Status field *value*: GitHub stamps every field
value with the date it was last written, which is when the item was set to Done. The workflow runs
daily and each run removes the items whose grace period has expired.

`GITHUB_TOKEN` carries repository scope only and cannot write a project, so the workflow supplies a
token with the `project` scope in `PXC_PROJECT_TOKEN`. Without it the run is skipped with a warning
instead of reddening a job that could not have done anything.

Environment:
    PXC_PROJECT_TOKEN     token with the `project` scope (secret)
    PXC_PROJECT_OWNER     login of the project owner, e.g. Pen-NineCat
    PXC_PROJECT_NUMBER    project number, the 5 in github.com/users/Pen-NineCat/projects/5
    GITHUB_REPOSITORY     owner/repo, set by Actions; only its issues and pull requests are
                          removed
    PXC_GC_GRACE_DAYS     days a Done item is kept before it is removed, default 2, 0 removes it
                          as soon as it is marked Done

Usage:
    python Tools/project_cleanup.py
    python Tools/project_cleanup.py --self-test
    python Tools/project_cleanup.py --dry-run
    python Tools/project_cleanup.py --days 0 --dry-run
"""

from __future__ import annotations

import argparse
import json
import os
import sys
import urllib.error
import urllib.request
from datetime import datetime, timedelta, timezone

API = "https://api.github.com"
STATUS_FIELD = "Status"
DONE_OPTION = "Done"
DEFAULT_GRACE_DAYS = 2

# A run that finds more than this is not a cleanup but a mass edit or a broken filter. Deleting
# nothing and failing is the reversible answer; --limit is the way to say "yes, that many".
MAX_DELETE_PER_RUN = 100

# A user-owned project answers `user`, an organization-owned one `organization`, and asking for the
# wrong kind is a GraphQL *error* rather than an empty result -- which is why the two are separate
# requests: one query naming both fails on the branch that does not apply.
PROJECT_QUERY = """
query($login: String!, $number: Int!) {
  %s(login: $login) { projectV2(number: $number) { ...Project } }
}
fragment Project on ProjectV2 {
  id
  field(name: "Status") { ... on ProjectV2SingleSelectField { id options { id name } } }
}
"""

# GitHub answers a wrong-kind lookup with this, and only this, message.
WRONG_OWNER_KIND = "Could not resolve to a"

# `updatedAt` on the Status value, not on the item: the item is stamped by any change to it, the
# value only by a write to this field, which is exactly "when this item was set to Done".
#
# The whole page is read before anything is deleted: a delete re-numbers the following pages, so
# deleting while paging skips items. Deleting by id afterwards is stable.
ITEM_PAGE_QUERY = """
query($project: ID!, $after: String) {
  node(id: $project) {
    ... on ProjectV2 {
      items(first: 100, after: $after) {
        pageInfo { hasNextPage endCursor }
        nodes {
          id
          type
          content {
            ... on Issue { number repository { nameWithOwner } }
            ... on PullRequest { number repository { nameWithOwner } }
          }
          fieldValueByName(name: "Status") {
            ... on ProjectV2ItemFieldSingleSelectValue { name updatedAt }
          }
        }
      }
    }
  }
}
"""

DELETE_MUTATION = """
mutation($project: ID!, $item: ID!) {
  deleteProjectV2Item(input: { projectId: $project, itemId: $item }) {
    deletedItemId
  }
}
"""


# The GraphQL client and the project lookup are copies of the ones in `review_state.py`, on purpose:
# a scheduled job reads its own file and nothing else, so changing the review transitions cannot
# break the cleanup at 00:30, when nobody is watching.


def Post(query: str, variables: dict, token: str) -> dict:
	"""Run one GraphQL request and return its `data`. Errors are hard: a silent no-op hides drift."""
	request = urllib.request.Request(
		f"{API}/graphql",
		data=json.dumps({"query": query, "variables": variables}).encode("utf-8"),
		method="POST",
		headers={
			"Accept": "application/vnd.github+json",
			"Authorization": f"Bearer {token}",
			"Content-Type": "application/json",
		},
	)
	try:
		with urllib.request.urlopen(request, timeout=30) as response:
			payload = json.loads(response.read().decode("utf-8"))
	except urllib.error.HTTPError as error:
		detail = error.read()[:400].decode("utf-8", "replace")
		raise RuntimeError(f"the API answered {error.code}: {detail}") from error
	except urllib.error.URLError as error:
		raise RuntimeError(f"the API is unreachable: {error.reason}") from error
	errors = payload.get("errors")
	if errors:
		raise RuntimeError("; ".join(str(item.get("message")) for item in errors))
	return payload.get("data") or {}


def IsWrongOwnerKind(message: str) -> bool:
	"""True for the error GitHub returns when a login is an organization and was asked for as a user."""
	return WRONG_OWNER_KIND in message


def FindProject(token: str, login: str, number: int) -> dict:
	"""Return the project's id, its `Status` field id and that field's options.
	The login is tried as a user and then as an organization: a project is owned by one or the
	other, so exactly one request can resolve it.
	"""
	for kind in ("user", "organization"):
		try:
			data = Post(PROJECT_QUERY % kind, {"login": login, "number": number}, token)
		except RuntimeError as error:
			if IsWrongOwnerKind(str(error)):
				continue
			raise
		project = (data.get(kind) or {}).get("projectV2")
		if not project:
			continue
		field = project.get("field") or {}
		if not field:
			raise RuntimeError(f"project #{number} has no field named {STATUS_FIELD}")
		return {
			"id": str(project.get("id") or ""),
			"field": str(field.get("id") or ""),
			"options": list(field.get("options") or []),
		}
	raise RuntimeError(f"project #{number} of {login} is not visible to the token")


def MatchOption(options: list[dict], name: str) -> str:
	"""Return the option id whose name is exactly `name`, or an empty string."""
	for option in options:
		if str(option.get("name") or "") == name:
			return str(option.get("id") or "")
	return ""


def ParseGraceDays(value: str) -> int:
	"""Return the grace period in days; empty means the default, anything else has to be a day count."""
	text = value.strip()
	if not text:
		return DEFAULT_GRACE_DAYS
	try:
		days = int(text)
	except ValueError as error:
		raise ValueError(f"PXC_GC_GRACE_DAYS is not a number of days: {text!r}") from error
	if days < 0:
		raise ValueError(f"PXC_GC_GRACE_DAYS cannot be negative, got {days}")
	return days


def ParseTimestamp(value: object) -> datetime | None:
	"""Return the timestamp GitHub sent as an aware UTC time, or `None` when it is unusable."""
	if not value:
		return None
	try:
		stamp = datetime.fromisoformat(str(value).replace("Z", "+00:00"))
	except ValueError:
		return None
	return stamp if stamp.tzinfo else stamp.replace(tzinfo=timezone.utc)


def IsExpired(item: dict, now: datetime, days: int) -> bool:
	"""True when the item has had its current status for at least `days` days.
	An item whose timestamp is missing or unreadable is never expired: deleting on a guess is the
	one mistake that cannot be undone.
	"""
	changedAt = item.get("changedAt")
	return changedAt is not None and (now - changedAt) >= timedelta(days=days)


def ReadItem(node: dict) -> dict:
	"""Flatten one project item into the fields this script decides on."""
	content = node.get("content") or {}
	value = node.get("fieldValueByName") or {}
	number = content.get("number")
	return {
		"id": str(node.get("id") or ""),
		"type": str(node.get("type") or "").lower(),
		"number": int(number) if number else 0,
		"status": str(value.get("name") or ""),
		"changedAt": ParseTimestamp(value.get("updatedAt")),
		"repository": str((content.get("repository") or {}).get("nameWithOwner") or ""),
	}


def SelectDone(items: list[dict], done: str) -> list[dict]:
	"""Return the items whose status is exactly `done`; every other item is left alone."""
	return [item for item in items if item.get("status") == done]


def IsOwnedBy(item: dict, repository: str) -> bool:
	"""True for a pull request or issue of `repository`; the board can hold other items too.

	A person or a Projects automation can move anything on the board, and this flow never added
	that item. Removing it would be irreversible and none of this script's business, so only the
	two content types and the one repository are deleted.
	"""
	return item["type"] in ("issue", "pull_request") and item["repository"] == repository


def ListItems(token: str, projectId: str) -> list[dict]:
	"""Return every item of the project, whatever its status."""
	items: list[dict] = []
	cursor = ""
	while True:
		data = Post(ITEM_PAGE_QUERY, {"project": projectId, "after": cursor or None}, token)
		connection = (data.get("node") or {}).get("items") or {}
		for node in connection.get("nodes") or []:
			items.append(ReadItem(node))
		pageInfo = connection.get("pageInfo") or {}
		if not pageInfo.get("hasNextPage"):
			return items
		cursor = str(pageInfo.get("endCursor") or "")
		if not cursor:
			raise RuntimeError("the project has more items but no cursor to continue from")


def DeleteItem(token: str, projectId: str, itemId: str) -> None:
	"""Delete one project item. The issue or pull request behind it is not touched."""
	data = Post(DELETE_MUTATION, {"project": projectId, "item": itemId}, token)
	if not (data.get("deleteProjectV2Item") or {}).get("deletedItemId"):
		raise RuntimeError("the delete mutation returned no item")


def Label(item: dict) -> str:
	"""Return a short name for a log line: `#12` for an issue or pull request, its type otherwise."""
	return f"#{item['number']}" if item["number"] else f"({item['type'] or 'item'})"


def SelfTest() -> int:
	assert ParseGraceDays("") == DEFAULT_GRACE_DAYS
	assert ParseGraceDays(" 3 ") == 3
	assert ParseGraceDays("0") == 0
	for bad in ("-1", "two"):
		try:
			ParseGraceDays(bad)
		except ValueError:
			pass
		else:
			raise AssertionError(f"{bad!r} was accepted as a grace period")
	# GitHub sends `Z`, an offset, or a value with fractional seconds; all three are the same as UT.
	assert ParseTimestamp("2026-01-08T12:00:00Z") == datetime(2026, 1, 8, 12, tzinfo=timezone.utc)
	assert ParseTimestamp("2026-01-08T20:00:00+08:00") == datetime(2026, 1, 8, 12, tzinfo=timezone.utc)
	assert ParseTimestamp("2026-01-08T12:00:00.123Z") == datetime(2026, 1, 8, 12, 0, 0, 123000, tzinfo=timezone.utc)
	assert ParseTimestamp("") is None
	assert ParseTimestamp(None) is None
	assert ParseTimestamp("yesterday") is None
	now = datetime(2026, 1, 10, 12, tzinfo=timezone.utc)
	day = timedelta(days=1)
	assert IsExpired({"changedAt": now - 2 * day}, now, 2)  # the boundary day counts as "full"
	assert IsExpired({"changedAt": now - 3 * day}, now, 2)
	assert not IsExpired({"changedAt": now - day}, now, 2)
	assert not IsExpired({"changedAt": None}, now, 2)
	assert IsExpired({"changedAt": now}, now, 0)  # a manual purge
	repository = "Pen-NineCat/Pxc"
	items = [
		ReadItem(
			{
				"id": "a",
				"type": "ISSUE",
				"content": {"number": 7, "repository": {"nameWithOwner": repository}},
				"fieldValueByName": {"name": "Done", "updatedAt": "2026-01-08T12:00:00Z"},
			}
		),
		ReadItem(
			{
				"id": "b",
				"type": "PULL_REQUEST",
				"content": {"number": 8, "repository": {"nameWithOwner": repository}},
				"fieldValueByName": {"name": "R2", "updatedAt": "2026-01-09T12:00:00Z"},
			}
		),
		ReadItem({"id": "c", "type": "DRAFT_ISSUE"}),
		ReadItem({"id": "d", "type": "ISSUE", "fieldValueByName": {"name": "done"}}),
		ReadItem(
			{
				"id": "e",
				"type": "ISSUE",
				"content": {"number": 9, "repository": {"nameWithOwner": repository}},
				"fieldValueByName": {"name": "Done", "updatedAt": "yesterday"},
			}
		),
		# Done, old enough, and not this repository's: the one mistake that cannot be undone.
		ReadItem(
			{
				"id": "f",
				"type": "ISSUE",
				"content": {"number": 10, "repository": {"nameWithOwner": "Other/Repository"}},
				"fieldValueByName": {"name": "Done", "updatedAt": "2025-12-01T00:00:00Z"},
			}
		),
		# A draft lives only on the board, so its body is not a repository item either.
		ReadItem(
			{
				"id": "g",
				"type": "DRAFT_ISSUE",
				"fieldValueByName": {"name": "Done", "updatedAt": "2025-12-01T00:00:00Z"},
			}
		),
	]
	assert items[0] == {
		"id": "a",
		"type": "issue",
		"number": 7,
		"status": "Done",
		"changedAt": datetime(2026, 1, 8, 12, tzinfo=timezone.utc),
		"repository": repository,
	}
	assert items[2]["status"] == "" and items[2]["changedAt"] is None
	assert items[2]["repository"] == ""
	done = SelectDone(items, DONE_OPTION)
	assert [item["id"] for item in done] == ["a", "e", "f", "g"], done
	owned = [item for item in done if IsOwnedBy(item, repository)]
	assert [item["id"] for item in owned] == ["a", "e"], owned
	assert not IsOwnedBy(items[5], repository)  # another repository
	assert not IsOwnedBy(items[6], repository)  # a draft on the board
	# `a` is two days old and goes; `e` has no usable timestamp, `f` and `g` are not ours.
	expired = [item for item in owned if IsExpired(item, now, 2)]
	assert [item["id"] for item in expired] == ["a"], expired
	assert Label(done[0]) == "#7"
	assert Label(items[2]) == "(draft_issue)"
	assert MatchOption([{"id": "a", "name": "Done"}], "Done") == "a"
	assert MatchOption([{"id": "a", "name": "Done"}], "done") == ""
	assert MatchOption([], "Done") == ""
	assert IsWrongOwnerKind("Could not resolve to an Organization with the login of 'Pen-NineCat'.")
	assert not IsWrongOwnerKind("Bad credentials")
	print("self-test ok")
	return 0


def ParseArguments() -> argparse.Namespace:
	parser = argparse.ArgumentParser(description="Remove the Done items from a project.")
	parser.add_argument("--self-test", action="store_true", help="run the pure tests and exit")
	parser.add_argument("--dry-run", action="store_true", help="print the removals, delete nothing")
	parser.add_argument("--days", type=int, help="grace period in days, overrides PXC_GC_GRACE_DAYS")
	parser.add_argument(
		"--limit",
		type=int,
		default=MAX_DELETE_PER_RUN,
		help="refuse the whole run when it would delete more items than this",
	)
	return parser.parse_args()


def main() -> int:
	arguments = ParseArguments()
	if arguments.self_test:
		return SelfTest()
	if arguments.limit < 1:
		raise RuntimeError(f"--limit has to be at least 1, got {arguments.limit}")
	if arguments.days is not None and arguments.days < 0:
		raise RuntimeError(f"--days cannot be negative, got {arguments.days}")
	graceDays = arguments.days
	if graceDays is None:
		graceDays = ParseGraceDays(os.environ.get("PXC_GC_GRACE_DAYS", ""))
	token = os.environ.get("PXC_PROJECT_TOKEN", "")
	if not token:
		print("::warning::PXC_PROJECT_TOKEN is not set, the Done items are not removed")
		return 0
	projectOwner = os.environ.get("PXC_PROJECT_OWNER", "")
	projectNumber = int(os.environ.get("PXC_PROJECT_NUMBER") or 0)
	if not projectOwner or projectNumber <= 0:
		raise RuntimeError("PXC_PROJECT_OWNER and PXC_PROJECT_NUMBER name the project")
	repository = os.environ.get("GITHUB_REPOSITORY", "")
	if not repository or "/" not in repository:
		raise RuntimeError("GITHUB_REPOSITORY is not set, this script is meant to run in Actions")
	project = FindProject(token, projectOwner, projectNumber)
	# A renamed option would otherwise turn the whole run into a silent no-op: fail instead.
	if not MatchOption(project["options"], DONE_OPTION):
		names = ", ".join(str(entry.get("name")) for entry in project["options"])
		raise RuntimeError(f"project #{projectNumber} has no {STATUS_FIELD} option {DONE_OPTION!r}; it has: {names}")
	items = ListItems(token, project["id"])
	done = SelectDone(items, DONE_OPTION)
	owned = [item for item in done if IsOwnedBy(item, repository)]
	now = datetime.now(timezone.utc)
	expired = [item for item in owned if IsExpired(item, now, graceDays)]
	print(
		f"project #{projectNumber}: {len(items)} items, {len(done)} with {STATUS_FIELD} {DONE_OPTION}, "
		f"{len(owned)} of them from {repository}, {len(expired)} past the {graceDays}-day grace period"
	)
	if not expired:
		return 0
	if len(expired) > arguments.limit:
		detail = (
			f"{len(expired)} items is more than the limit of {arguments.limit}; "
			"rerun with --limit if that many is intended"
		)
		if not arguments.dry_run:
			raise RuntimeError(f"{detail}; nothing was deleted")
		print(f"::warning::dry run: {detail}")
		return 0
	failures: list[str] = []
	for item in expired:
		label = Label(item)
		if arguments.dry_run:
			print(f"::notice::dry run: {label} would be removed from project #{projectNumber}")
			continue
		try:
			DeleteItem(token, project["id"], item["id"])
		except RuntimeError as error:
			failures.append(f"{label}: {error}")
			print(f"::warning::{label} was not removed: {error}")
			continue
		print(f"removed {label} from project #{projectNumber}")
	if failures:
		raise RuntimeError(f"{len(failures)} of {len(expired)} items were not removed")
	return 0


if __name__ == "__main__":
	try:
		raise SystemExit(main())
	except SystemExit:
		raise
	except Exception as error:
		# A cleanup that could not run must be visible: the board would keep growing silently.
		print(f"::error::the Done items were not removed: {error}")
		raise SystemExit(1)
