---
id: troubleshooting
title: Troubleshooting
description: Diagnose missing messages, waiting or paused downloads, RTC sessions and local help resources.
section: Operations
order: 100
revision: 1
previous: lifecycle
next: limits
---

## Start with diagnostics {#diagnostics}

Handle each diagnostic returned by `pump()` and the error in each `TransferResult`. Note the operation ID and whether the problem is a pending proposal, a suspended transfer or a completed failed run. Keep device keys, message bodies and authentication credentials out of diagnostic reports. Do not disable signature or permission checks to make an error disappear.

## A message is pending or missing {#messages}

1. Confirm both peers pin the same independently trusted owner key and use distinct persistent identities.
2. Check the owner has certified the channel, role and member assignment. No implicit everyone role grants access.
3. Pump synchronization until the client applies those controls; then check that the authority receives the proposal and returns a receipt.
4. Inspect `IngestResult` and owner decisions. A pending proposal is not an accepted history entry. Changing its HLC cannot restore rights.

If a private message is locked, synchronize its authorized epoch/key share. Do not reuse an old epoch after a view-right revocation. See [private channels](doc:authorization#rights).

## A download waits, pauses or cannot resume {#downloads}

| Symptom | Check and next action |
| --- | --- |
| `Download paused` or ordinary download rejects a paused job | This is the recorded user intent. After synchronizing rights, explicitly call `resumeDownload(operationId, newCallback)` |
| Automatic work never starts | Check `automaticResume`, the saved `paused` flag, synchronized authority frontier and a positive source availability reply |
| `Saved download is unavailable or unauthorized` | Load the original signed message, keys and pinned roots. A removed reference or known revocation invalidates the job; saved bytes grant no rights |
| `Attachment provider capacity reached` | Wait for an active slot or adjust the configured concurrency; a paused job already frees its slot |
| Source exhausted or disconnected | Attach an authorized connected source with a complete verified copy; automatic retained jobs retry with bounded backoff |
| Restart loses the job | Verify `resumeAfterRestart`, same device identity/cache/history and a journal committed before interruption. Uncheckpointed blocks may need another download |
| Cache cannot be opened | Close the other live provider and verify cache identity/schema. Use another cache for another identity; do not edit the journal to bypass ownership |

Resuming registers a new callback. The previous invocation ended once; it cannot later report success. Missing source availability and manual pause are different states. See [transfer recovery](doc:attachments#restart).

## Calls have no frames {#rtc}

Check a joined voice room, local/remote certified permissions, authenticated sessions and regular provider pumping. Check matching encoded capabilities, active camera/screen flags and frame clock. Reserve three distinct datagram channels. The defaults do not capture devices automatically: your application must supply frames or attach its pipelines. See [RTC integration](doc:rtc#pipelines).

## Help does not open or a search is empty {#help}

Copy the complete `Documentation` folder, including `DocData` and the graph bundle. Open `Documentation.html` with a correctly encoded local file URL and preserve its `#/en/...` or `#/fr/...` fragment. Do not copy only the HTML, substitute an ESM-only bootstrap or rely on a CDN. A host WebView's file/storage restrictions may require integration changes in that host.

Search is local. Clear active language/content filters before widening a query; results can link directly to the matching section. Ctrl+K opens the search dialog. If bookmarks or notes do not persist, check the host's local-storage policy rather than changing the manual's page IDs.
