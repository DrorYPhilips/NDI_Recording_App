# Open items: NDI Recorder documentation

Status of the four documents in `docs\`:
- 4.D00 IFU: rebuilt, NDI-only, clean document (not tracked).
- 5.D00 Installation guide: rebuilt, NDI-only, clean document (not tracked).
- 6.D00 Validation plan: rebuilt, NDI-only, clean document (not tracked).
- 8.D00 Validation report: updated with Word tracked changes.

## To do

- [ ] **track-4d00-ifu**: Redo 4.D00 as tracked changes against the original. Current copy is Version 1.1 with 5 screenshots.
- [ ] **track-5d00-install**: Redo 5.D00 as tracked changes against the original.
- [ ] **track-6d00-plan**: Redo 6.D00 as tracked changes against the original.
- [ ] **confirm-windows-hw**: Confirm supported Windows version and hardware minimums. Not in `src\main.cpp` or `README.md`, so TBD.
- [ ] **confirm-build-number**: Resolve the conflict. `build-number.txt` says 27, a screenshot shows Build 23.
- [ ] **define-ndi-req-ids**: Define NDI requirement IDs. Currently TBD in the validation documents.
- [ ] **confirm-release-location**: Confirm the release location. Currently TBD in 8.D00.
- [ ] **verify-independent-sentence**: Verify the sentence "conducted independently of other Philips entities" in 8.D00 (P65). It is kept unchanged and is unverified.
- [ ] **confirm-doc-numbers-revs**: Confirm document numbers and revisions. The numbers come from filenames only. Revision 1.1 is an assumption matching 4.D00 and 6.D00.
- [ ] **verify-ui-labels**: Verify the "Apply IP" and "Save to" button labels in the IFU against the app.
- [ ] **visual-check-docs**: Open all four documents in Word and check layout and tracked-change display. Nothing has been rendered yet.
- [ ] **run-validation-tests**: Run VP-01 to VP-14 from 6.D00 and record results, testers, dates and deviations. All results in 8.D00 are currently "Not run".
