/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "OSReauthenticator.h"

#include "mozilla/MacStringHelpers.h"

using namespace mozilla;

#include <CoreFoundation/CoreFoundation.h>
#include <LocalAuthentication/LocalAuthentication.h>
#include <Security/Authorization.h>
#include <Security/AuthorizationTags.h>

static const int32_t kPasswordNotSetErrorCode = -1000;

// Used before 10.12. LAContext is nil before 10.10, so its reply block would
// never run. 10.10 throws on LAPolicyDeviceOwnerAuthentication, and 10.11 fails
// with -1000, which would be mistaken for kPasswordNotSetErrorCode.
static nsresult ReauthenticateUserWithAuthorizationServices(
    const nsAString& aPrompt, /* out */ bool& aReauthenticated) {
  NSAutoreleasePool* pool = [[NSAutoreleasePool alloc] init];

  // aPrompt is only a sentence fragment, because LocalAuthentication adds the
  // application name. This dialog shows the text as it is.
  NSString* prompt = [NSString
      stringWithFormat:@"%@: %@.\n\n",
                       [[NSBundle mainBundle]
                           objectForInfoDictionaryKey:@"CFBundleName"],
                       mozilla::XPCOMStringToNSString(aPrompt)];
  const char* promptUTF8 = [prompt UTF8String];

  AuthorizationItem right = {"system.login.screensaver", 0, nullptr, 0};
  AuthorizationRights rights = {1, &right};
  AuthorizationItem promptItem = {kAuthorizationEnvironmentPrompt,
                                  strlen(promptUTF8),
                                  const_cast<char*>(promptUTF8), 0};
  AuthorizationEnvironment environment = {1, &promptItem};
  AuthorizationFlags flags =
      kAuthorizationFlagInteractionAllowed | kAuthorizationFlagExtendRights;

  AuthorizationRef authorization = nullptr;
  OSStatus status =
      AuthorizationCreate(&rights, &environment, flags, &authorization);
  aReauthenticated = status == errAuthorizationSuccess;
  if (authorization) {
    AuthorizationFree(authorization, kAuthorizationFlagDestroyRights);
  }

  [pool release];
  return NS_OK;
}

API_AVAILABLE(macos(10.12))
static nsresult ReauthenticateUserWithLocalAuthentication(
    const nsAString& aPrompt, /* out */ bool& aReauthenticated,
    /* out */ bool& aIsBlankPassword) {
  // The idea here is that we ask to be authorized to unlock the user's session.
  // This should cause a prompt to come up for the user asking them for their
  // password. If they correctly enter it, we'll set aReauthenticated to true.

  LAContext* context = [[LAContext alloc] init];
  NSString* prompt = mozilla::XPCOMStringToNSString(aPrompt);

  dispatch_semaphore_t sema = dispatch_semaphore_create(0);

  __block BOOL biometricSuccess = NO;     // mark variable r/w across the block
  __block BOOL errorPasswordNotSet = NO;  // mark variable r/w across the block

  // Note: This is an async callback in an already-async Promise chain.
  [context evaluatePolicy:LAPolicyDeviceOwnerAuthentication
          localizedReason:prompt
                    reply:^(BOOL success, NSError* error) {
                      dispatch_async(dispatch_get_main_queue(), ^{
                        // error is not particularly useful in this context, and
                        // we have no mechanism to really return it. We could
                        // use it to set the nsresult, but this is a best-effort
                        // mechanism and there's no particular case for
                        // propagating up XPCOM. The one exception being a user
                        // account that has no passcode set, which we handle
                        // below.
                        errorPasswordNotSet =
                            error && [error code] == kPasswordNotSetErrorCode;
                        biometricSuccess = success || errorPasswordNotSet;
                        dispatch_semaphore_signal(sema);
                      });
                    }];

  // What we want to do here is convert this into a blocking call, since
  // our calling methods expect us to block and set aReauthenticated on return.
  dispatch_semaphore_wait(sema, DISPATCH_TIME_FOREVER);
  dispatch_release(sema);
  sema = nullptr;

  aReauthenticated = biometricSuccess;
  aIsBlankPassword = errorPasswordNotSet;

  [context release];
  return NS_OK;
}

nsresult ReauthenticateUserMacOS(const nsAString& aPrompt,
                                 /* out */ bool& aReauthenticated,
                                 /* out */ bool& aIsBlankPassword) {
  if (@available(macOS 10.12, *)) {
    return ReauthenticateUserWithLocalAuthentication(aPrompt, aReauthenticated,
                                                     aIsBlankPassword);
  }
  aIsBlankPassword = false;
  return ReauthenticateUserWithAuthorizationServices(aPrompt, aReauthenticated);
}
