# Privacy Policy: Expense Tracker Plus Plus

*Effective 1 December 2026 (version 2.1). Previous version: 4 October 2026. Publisher: Nipun Chugh ([GitHub: Nipunchugh10](https://github.com/Nipunchugh10)).*

Expense Tracker Plus Plus is a personal-finance app that works on your own computer. **I do not collect, receive, sell or share your data.** There are no online accounts, no advertising and no analytics or tracking in the app. The logins added in version 2.1 exist only on your computer.

## What the app stores, and where

Everything you enter (transactions, subscriptions, budgets, goals, exchange rates and category rules) is stored **only on your device**, encrypted with your login (see below):

- Version downloaded from GitHub: in `%APPDATA%\ExpenseTrackerPlusPlus` (or the folder named by the `EXPENSE_TRACKER_DATA_DIR` environment variable).
- Version installed from the Microsoft Store: in `Documents\Expense Tracker Plus Plus`.

Each login has its own subfolder, `accounts\<random id>\`. Only the theme and the "sync rates on launch" choice are kept outside the logins, in `settings.json`.

**File > Open data folder** opens the folder in use. If Windows backs up your Documents folder to OneDrive (a Windows setting you control), the Store version's data file is included in that backup like any other document; the app itself never uploads anything.

The app never asks for bank, card, PIN or tax details. You type your own amounts and descriptions, and nothing is connected to a bank.

## Logins and encryption (version 2.1)

- You create a **Login ID and password** in the app. Several people can use one computer, each with their own login and separate data.
- Your data is **encrypted with AES-256** using Windows' built-in cryptography. The key that opens it is made from your password (PBKDF2-SHA256, 600,000 rounds). Without your password the files cannot be read, even if someone copies them.
- **Your password is never stored**, not even in scrambled form. The app checks it by trying to unlock your data.
- When you create a login, the app shows a **recovery key** once. It opens your data if you forget your password. Keep it somewhere other than your computer.
- **If you lose both your password and your recovery key, your data cannot be recovered by anyone, including the publisher.** There is no reset by email, because nothing is ever sent to a server.
- Closing the app or choosing **Lock** removes your data and keys from memory; the app always asks for your password again.
- When you update from version 2.0 or earlier, the app moves your existing data into the login you create, encrypts it, checks the encrypted copy, and then deletes the old unencrypted files. Backups or CSV files you exported earlier are not touched; delete them yourself if you no longer need them.

## What leaves your device

The app makes **one kind of network request**: when it starts (and when you choose **Tools > Sync Exchange Rates Now**) it downloads the latest public exchange rates.

- It is a plain `GET` request to `open.er-api.com` (ExchangeRate-API), or, if that fails, to `api.frankfurter.dev` (European Central Bank reference rates).
- The request contains **none of your data**: no amounts, descriptions, categories or any other ledger information. Like any web request, the server can see your IP address and the app's name and version (`ExpenseTrackerPlusPlus/1.0`). Those services have their own privacy policies.
- You can turn it off with **Tools > Sync Rates on Launch**. Without internet, the app keeps using the last saved rates.

## Backups and exports

Files are created only when you choose to export, are saved where you choose, and every export asks for your password first.

- **Backups** (`.etppbackup`) and **family backups** (`.etppfamily`, all logins on the computer) are **encrypted**: each login's data opens only with that login's password or recovery key.
- **CSV, JSON and report** files are **not encrypted**, so anyone who gets them can read them. The app warns you before saving one. Keep them somewhere safe and delete them when you no longer need them.

## Microsoft Store

If you install the app from the Microsoft Store, Microsoft may collect installation and diagnostic information under its own privacy statement. The publisher only sees aggregate Store reports (for example, number of acquisitions and crash reports) in Partner Center.

## Deleting your data

Uninstalling the app (Store version) or deleting the downloaded files does **not** delete your data, so you can reinstall without losing anything. To delete one person's data, log in and choose **File > Account > Delete This Login**. To delete everything, delete the data folder listed above (**File > Open data folder** opens it). Use **File > Export Backup** first if you want to keep a copy.

## Children

The app is not directed at children and collects no personal information from anyone.

## Changes and contact

If this policy changes, the new version will be published at this address with a new effective date. Questions or concerns: open an issue at <https://github.com/Nipunchugh10/Expense-Tracker-Plus-Plus/issues>.
