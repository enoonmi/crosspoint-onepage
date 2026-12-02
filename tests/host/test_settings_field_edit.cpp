#include <string>

#include "AnxSettingsFieldEdit.h"
#include "test_harness.h"

// What each settings field does with an empty entry.
//
// Why this suite exists
// ---------------------
// The three editable fields on the Anx Sync settings screen react differently to an
// empty entry, and each difference is deliberate:
//
//   URL       empty clears it - the user needs a way to point at a different server
//             or turn sync off
//   username  empty clears it - not a secret, and no "unchanged" meaning worth keeping
//   password  empty KEEPS it - opening the field and confirming without typing is an
//             easy accident on an e-ink keyboard, and erasing a working password
//             breaks the sync silently
//
// Getting one wrong is invisible until a sync fails, which is why the rules are here
// rather than inline in four lambdas.
using anx::SettingsFieldEdit;
using Action = anx::SettingsFieldEdit::Action;
using Field = anx::SettingsFieldEdit::Field;

namespace {

void testUrlField() {
  anxtest::beginSuite("SettingsFieldEdit: URL");

  // A real URL is stored.
  ANX_CHECK(SettingsFieldEdit::decide(Field::Url, "https://cloud.example.com/dav") == Action::Set);

  // Empty clears it, so the user can turn sync off or switch servers.
  ANX_CHECK(SettingsFieldEdit::decide(Field::Url, "") == Action::Clear);

  // A bare scheme counts as empty. The keyboard is prefilled with "https://", so
  // confirming without typing produces exactly this; treating it as a URL would leave
  // the device "configured" against a server with no host, and the first sync would
  // fail with a network error instead of "set the URL first".
  ANX_CHECK(SettingsFieldEdit::decide(Field::Url, "https://") == Action::Clear);
  ANX_CHECK(SettingsFieldEdit::decide(Field::Url, "http://") == Action::Clear);

  // Anything with a host is a real attempt, even a wrong one: judging it here would
  // duplicate CredentialUrl, and the first request gives a better error.
  ANX_CHECK(SettingsFieldEdit::decide(Field::Url, "https://h") == Action::Set);
  ANX_CHECK(SettingsFieldEdit::decide(Field::Url, "ftp://host") == Action::Set);

  anxtest::endSuite("SettingsFieldEdit: URL");
}

void testUsernameField() {
  anxtest::beginSuite("SettingsFieldEdit: username");

  ANX_CHECK(SettingsFieldEdit::decide(Field::Username, "reader") == Action::Set);
  ANX_CHECK(SettingsFieldEdit::decide(Field::Username, "") == Action::Clear);

  anxtest::endSuite("SettingsFieldEdit: username");
}

void testPasswordField() {
  anxtest::beginSuite("SettingsFieldEdit: password");

  ANX_CHECK(SettingsFieldEdit::decide(Field::Password, "hunter2") == Action::Set);

  // The case that matters: an empty entry must never clear a stored password. On an
  // e-ink keyboard this is a one-key accident, and the failure only shows up at the
  // next authentication attempt.
  ANX_CHECK_MSG(SettingsFieldEdit::decide(Field::Password, "") == Action::Keep,
                "an empty password entry must not erase the stored one");

  // Whitespace is not empty: the user typed something, and a password may legitimately
  // contain spaces.
  ANX_CHECK(SettingsFieldEdit::decide(Field::Password, " ") == Action::Set);

  anxtest::endSuite("SettingsFieldEdit: password");
}

void testEmptyEntryMeansDifferentThingsPerField() {
  anxtest::beginSuite("SettingsFieldEdit: the same input, three answers");

  // Spelled out explicitly because this is the whole point of the class: one input,
  // three different meanings, and the wrong one is silent.
  ANX_CHECK(SettingsFieldEdit::decide(Field::Url, "") == Action::Clear);
  ANX_CHECK(SettingsFieldEdit::decide(Field::Username, "") == Action::Clear);
  ANX_CHECK(SettingsFieldEdit::decide(Field::Password, "") == Action::Keep);

  anxtest::endSuite("SettingsFieldEdit: the same input, three answers");
}

void testPrefill() {
  anxtest::beginSuite("SettingsFieldEdit: prefill");

  // The URL field gets a scheme so the user does not have to type one on an e-ink
  // keyboard; the stored URL replaces it once there is one.
  ANX_CHECK_EQ_STR("https://", SettingsFieldEdit::prefill(Field::Url, ""));
  ANX_CHECK_EQ_STR("https://host/dav", SettingsFieldEdit::prefill(Field::Url, "https://host/dav"));

  // A username is not secret, so showing it saves retyping.
  ANX_CHECK_EQ_STR("reader", SettingsFieldEdit::prefill(Field::Username, "reader"));
  ANX_CHECK_EQ_STR("", SettingsFieldEdit::prefill(Field::Username, ""));

  // The password is never prefilled, even when one is stored: the value would be put
  // into the keyboard buffer, and one accidental toggle of the show-password control
  // on a shared device reveals it.
  ANX_CHECK_MSG(SettingsFieldEdit::prefill(Field::Password, "hunter2").empty(),
                "a stored password must never be prefilled");

  anxtest::endSuite("SettingsFieldEdit: prefill");
}

void testPrefillThenDecideRoundTripsAsKeep() {
  anxtest::beginSuite("SettingsFieldEdit: prefill then confirm");

  // The accident this models: the user opens the URL field, changes nothing, confirms.
  // The prefill was "https://" only because nothing was stored, so that clears - which
  // is correct, nothing was stored anyway.
  ANX_CHECK(SettingsFieldEdit::decide(Field::Url, SettingsFieldEdit::prefill(Field::Url, "")) ==
            Action::Clear);

  // With a URL stored, the prefill is that URL, so confirming without editing stores
  // the same value again - harmless.
  ANX_CHECK(SettingsFieldEdit::decide(Field::Url, SettingsFieldEdit::prefill(Field::Url, "https://h/dav")) ==
            Action::Set);

  // And the password: prefill is empty, so confirming without typing keeps whatever was
  // stored. This is the accident the rule exists for.
  ANX_CHECK_MSG(SettingsFieldEdit::decide(Field::Password, SettingsFieldEdit::prefill(Field::Password, "hunter2")) ==
                    Action::Keep,
                "confirming an untouched password field must keep the stored password");

  anxtest::endSuite("SettingsFieldEdit: prefill then confirm");
}

void testPasswordMaskIsNotAValue() {
  anxtest::beginSuite("SettingsFieldEdit: the password mask");

  // The row shows "******" when a password is set. That string must never be what gets
  // stored: if it were treated as the field's value, saving the screen would replace a
  // real password with six asterisks.
  ANX_CHECK(SettingsFieldEdit::decide(Field::Password, SettingsFieldEdit::kPasswordMask) == Action::Set);
  ANX_CHECK_MSG(std::string(SettingsFieldEdit::kPasswordMask) != std::string(),
                "the mask is non-empty, so it is stored if it ever reaches decide()");

  anxtest::endSuite("SettingsFieldEdit: the password mask");
}

}  // namespace

void runSettingsFieldEditTests() {
  testUrlField();
  testUsernameField();
  testPasswordField();
  testEmptyEntryMeansDifferentThingsPerField();
  testPrefill();
  testPrefillThenDecideRoundTripsAsKeep();
  testPasswordMaskIsNotAValue();
}
