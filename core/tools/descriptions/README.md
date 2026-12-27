# The ingredient descriptions

`build.py` makes `core/data/ingredient_descriptions.db`, an SQLite file with what each ingredient is for and who should not
use it. The phone apps and the server of version 3 read it, so none of them needs internet. Versions 1 and 2 have a copy in
`MRS/database`.

## Making new descriptions

1. Build the core for Windows ([README](../../README.md#building)).
2. In `core`, with an empty folder outside the project for the answers:

   ```powershell
   python tools/descriptions/build.py <folder>
   ```

   It asks RxNav and openFDA only for ingredient names. If it stops, start it again with the same folder and it goes on
   from there. For fresh descriptions, use a new folder. openFDA allows 1,000 requests a day without a key.
3. **Raise the minor number of the app's version**, such as from 3.0 to 3.1, and its `versionCode`
   (`swetsandhya/android/app/build.gradle.kts`). People get new descriptions only by updating the app.
4. Copy the file to `MRS/database` in versions 1 and 2.

`<folder>/without-description.txt` lists the ingredients that got none.

## How a label is chosen

openFDA has labels of products, often hundreds for one ingredient. For each ingredient, in this order:

1. Labels of homeopathic products are left out. They use the same names for something else.
2. Text that says how much to take of one product is never used, nor text that is only a title.
3. A label for this ingredient alone comes before one for a combination.
4. One with "Purpose", for sale without prescription, comes first if at least a quarter of the ingredient's labels have it.
5. One for something to swallow comes before an injection, drops or a cream.
6. Of the ten newest that are left, the wording that most of them share is taken, from its newest label.

Some labels say nothing true about the ingredient. The only label with ferrous bisglycinate, a form of iron, is of a birth
control pill. [`left-out.txt`](left-out.txt) lists 118 such ingredients. They get no description, because none is better than a wrong
one. After making new descriptions, read them and bring the list up to date.

The core cleans up the text with the same rules as in an online lookup. Advice that is the same on many labels, such as
"Carefully consider the potential benefits and risks", is skipped when the use follows it. A US name in the text is replaced
by the name on the packet, such as "acetaminophen" by "paracetamol".

**Known weak spots.** A combination can stand for an ingredient that has no label of its own (53 of 1,107), such as
clavulanic acid. Some descriptions suit another form than the one in the packet: timolol is described as tablets for blood pressure,
although packets here are often eye drops. Claude read the beginning of every text to make the list. Nobody with medical training has read them.

## What is in the file

| Table | Holds |
|---|---|
| `ingredient` | `name`, `purpose`, `do_not_use`, `us_name`, `is_combination`, and the label they come from: `label` (its set id, also at [DailyMed](https://dailymed.nlm.nih.gov)) and `label_date` |
| `about` | `source`, and `date`, the day of openFDA's data |

`PRAGMA user_version` is the format. The app opens only the one it knows.

openFDA's data is in the public domain ([terms](https://open.fda.gov/terms/)). It says not to rely on it for decisions about
medical care.
