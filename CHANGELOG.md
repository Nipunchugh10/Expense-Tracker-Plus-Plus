# Changelog

## 2.1.0 (2027-01-01)

### Added: logins and encryption
- **Logins.** On first start you create a Login ID and password. Several people can share one PC, each with their own login and separate data. The app always opens on the login screen; closing it logs you out.
- **Your data is encrypted** with AES-256 (Windows' built-in cryptography). The key comes from your password (PBKDF2-SHA256, 600,000 rounds). Your password is never stored. Copied data files cannot be read without it, and a changed or swapped file is refused.
- **Recovery key.** Shown once when you create a login (Copy, or Save as a text file). **Forgot password?** on the login screen sets a new password with it, and then gives you a new recovery key.
- **Lock**: the red Lock button at the right end of the tabs, **Ctrl+L** or **File > Lock**. It saves, removes your data and keys from memory and returns to the login screen.
- **Updating from 2.0.x**: a one-time "Protect your data" screen. Your data moves into the login you create, is encrypted and checked, and only then are the old unencrypted files deleted (the Store version can also delete the old copy in `%APPDATA%`).
- **Encrypted backups** (`.etppbackup`): File > Export Backup (encrypted). A backup opens only with its login's password or recovery key, on any PC.
- **Moving to a new PC**: "Moving from another computer? Open a backup" on the login screen recreates your login with the same password and recovery key, and restores your data, category rules and theme.
- **Family backup** (`.etppfamily`): File > Back Up All Logins on This PC copies every login, still encrypted. Opening it on another PC adds all the logins; each opens only with its own password.
- **Every export asks for your password.** CSV, JSON and report exports also warn that the file will not be protected.
- **File > Account**: Change Password, Get a New Recovery Key, Delete This Login.

### Changed: simpler screens
- **One-click month picker** (◀ November 2026 ▶) on the Dashboard, Budget, Analytics and the report window.
- **Dashboard**: + Add transaction button; one "Needs your attention" box with Review, See all and Add rate buttons; cards renamed Income, Spent (with the monthly budget bar), Left over and Savings rate; the pie keeps its legend inside the space by folding small categories into "Other".
- **Faster forms**: the cursor starts in the first box; amount boxes start empty and accept 12.50, 12,50, 1,234.56 or 1.234,56; **Add & next** keeps the Add window open; Enter saves; **Ctrl+N** adds a transaction from any tab.
- **Expenses**: filters in one row with a Period choice (This month, Last month, This year, Last year, Custom dates) and More filters; ID and Currency columns removed, amounts right-aligned; double-click a row to edit, right-click to Duplicate; footer in plain words.
- **Subscriptions**: table with 7 columns instead of 10; "Paused" and "Ended" shown as tags; time of day, end date, active and note under More options.
- **Budget**: × removes a category budget; status words On track / Close to limit / Over by; empty boxes instead of 0.00.
- **Goals**: Add money and Take out buttons; new goals get the next colour automatically.
- **Plain words** across the app (for example "Left over" instead of "Net Cash Flow", "Everyday spending per day" instead of "Discretionary burn / day").
- **Undo / Redo buttons** in the status bar; **Help > Keyboard Shortcuts** (F1).
- **Reset Everything** moved from the Dashboard to the File menu. Its backup copy is encrypted.
- The welcome screen's "I have a backup" button is replaced by the login screen's "Open a backup" link and File > Restore from Backup.

### Compatibility
- Data now lives in `accounts\<login>\ledger.etpp` (encrypted) instead of `expenses.json`. The ledger format inside the encryption is unchanged.
- File > Restore from Backup still opens old unencrypted backups and `expenses.json` files, with a warning to delete them afterwards.
- Older app versions cannot open 2.1 data. Keep a 2.0 backup if you may need to go back.

## 2.0.4 (2026-11-08)

### Fixed
- **CSV import no longer misreads European amounts.** Before this release, an amount written with a decimal comma, such as `12,50`, was silently imported as 1,250.00. The decimal mark is now worked out for each file. When a single amount doesn't match the rest of the file, that row is skipped with a clear reason; the amount is never read 100 times too large.
- Rows with an empty Currency column now get your base currency instead of INR.

### Added
- CSV files that use semicolons, tabs or `|` between fields are recognised automatically (the usual format in Excel in many European languages).
- Amounts like `1.234,56`, `1 234,56`, `1'234.56` and `1,23,456.78` are read correctly.
- Dates written as `DD/MM/YYYY`, `MM/DD/YYYY`, `DD.MM.YYYY` or with a time of day are accepted, as well as `YYYY-MM-DD`. A day above 12 tells the app which order the file uses. When the file doesn't say (for example `03/04/2026`), your Windows region settings decide. How the file was read is listed under **Details** after the import.

## 2.0.3 (2026-10-07, published on the Microsoft Store 2026-10-08)

### Changed
- **Microsoft Store version: data now lives in `Documents\Expense Tracker Plus Plus`.** Microsoft did not approve the `unvirtualizedResources` capability the Store package used to keep data in `%APPDATA%`, so the capability is removed. Inside `%APPDATA%`, Windows would otherwise hide a Store app's new files in a private folder that Explorer cannot open and that is deleted on uninstall. On its first run the Store version copies existing data from `%APPDATA%\ExpenseTrackerPlusPlus` (the original stays as a backup). The version downloaded from GitHub keeps using `%APPDATA%\ExpenseTrackerPlusPlus`, unchanged.
- Privacy policy and README updated accordingly.

## 2.0.2 (2026-10-06)

### Added
- **Savings transactions.** A fifth type, **Savings**, next to Expense, Subscription, Income and Transfer. Money you set aside shows as an outflow (red) with a teal **SAVINGS** badge, is listed under its own Savings total in the Expenses footer, and the Dashboard shows how much you saved in the selected month and what is left after spending and savings. Savings are not counted as spending, so they never use up a budget. Filter the list by **Savings**, and import `savings` as a Type in CSV files.
- **Subscriptions found in past payments.** After a CSV import (and any time from **Tools > Find Subscriptions in Past Payments...**), payments of type Subscription that repeat on a regular schedule are recognised: weekly, monthly (including bills on the 31st), yearly, or every N days (such as 28-day mobile plans). A dialog lists them with amount, cycle, number of payments and next renewal. The ones you choose become subscriptions, linked to their past payments, so nothing is recorded twice. Payments that stopped are added paused. Names with a single payment or irregular dates are listed instead of guessed.
- **Auto-categorized CSV import.** Rows with an empty Category get one from your category rules, instead of "General". A category written in the file is always kept.
- Default category rules for **Shopping** (Amazon, Flipkart, Myntra, IKEA, ...) and **Health** (pharmacy, Apollo, hospital, doctor, ...), plus "amazon prime" for Entertainment. These are the defaults for new users and **Reset to defaults**; saved rules are not changed.

### Changed
- **Transfers now count as spending.** Money sent to another account or person (type Transfer) is included in Total Expenses, budgets, the spending pie chart, the monthly charts, Analytics, reports and the Expenses footer, like any other outgoing payment. Record money you receive as Income, and money you set aside as Savings.
- The Expenses footer always shows **this month's savings**, whatever the filter.

### Fixed
- The CSV import message for an unknown Type now lists every accepted value.

### Compatibility
- Data files that contain savings are written as schema version 3. Older app versions (2.0.0, 2.0.1) open such files **read-only** instead of dropping the savings rows. Files without savings stay version 2 and work in every 2.x version.

## 2.0.1 (Microsoft Store submission; replaced by 2.0.3)

### Added
- `PRIVACY.md`: the full privacy policy.
- Microsoft Store packaging (`packaging/`): MSIX manifest, tile logos and a build script. The logos are generated by `resources/make_icon.ps1 -StoreAssetsDir`.
- **Help > About** dialog: version, publisher, licence, links, "Rates by ExchangeRate-API" and the third-party licence texts.
- `THIRD_PARTY_NOTICES.txt` (also embedded in the executable).
- GitHub Actions workflow that builds the executable and runs the unit tests.
- Code signing policy section in the README.

### Changed
- App name, version and publisher now live in one header (`include/AppInfo.h`), which the Windows version info also reads.

## 2.0.0

The app was renamed **Expense Tracker Plus Plus** and largely rewritten.

### Added
- Income and transfers, cash flow and savings rate.
- Subscriptions with renewal time, flexible renewal periods, automatic or manual recording and renewal reminders.
- Multi-currency totals with live exchange-rate sync (open.er-api.com, frankfurter.dev fallback).
- Category budgets, savings goals and a month-end forecast.
- Auto-categorization with user-defined rules.
- Undo / redo for transactions.
- HTML and Markdown monthly reports.
- Six themes.
- Welcome screen with a feature carousel.
- Full backup export, and restore from backup with Replace or Merge.
- App icon and Windows version information.
- Unit tests (`tests/`, run with `ctest`).
- `run.bat` / `run.ps1`: incremental build, then start.

### Changed
- Amounts are stored as integer minor units, so totals are exact.
- One shared set of validators for every input path.
- Saves are atomic, with a `.bak` copy. Unreadable files are backed up and never overwritten. Files from a newer version open read-only.
- Data now lives in `%APPDATA%\ExpenseTrackerPlusPlus` (override with `EXPENSE_TRACKER_DATA_DIR`). Data from `%APPDATA%\ExpenseTrackerPlus` is migrated automatically.
- CSV import follows RFC 4180, detects Windows-1252 and duplicates, and guards against formula injection.
- Totals, charts and lists are recomputed only when data changes, so 200,000 transactions stay responsive.

### Fixed
- CSV imports being lost on restart.
- Duplicate transaction IDs.
- A crash on a malformed JSON file.
- Month-end drift in recurring bills, and recurring bills that never ran.
- A hard-coded `$` currency symbol.
- A broken `build.bat` and a README that did not match the code.
- Merging the same backup twice re-adding subscription payments.
