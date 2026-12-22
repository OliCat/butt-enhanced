//
//  AskForMicPermission.m
//  butt
//
//  Created by Daniel Nöthen on 26.09.20.
//  Copyright © 2020 Daniel Nöthen. All rights reserved.
//

#import <Foundation/Foundation.h>
#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <dispatch/dispatch.h>
#import "gettext.h"


#include "butt.h"

void showAlert() {
    if (g_headless_mode) {
        printf("⚠️  ACCÈS MICROPHONE NON AUTORISÉ: butt n'a pas accès au microphone.\n");
        printf("    Veuillez autoriser votre application de terminal (Terminal, iTerm ou zsh) dans:\n");
        printf("    Réglages Système -> Confidentialité et sécurité -> Microphone\n");
        fflush(stdout);
        return;
    }
    
    dispatch_async(dispatch_get_main_queue(), ^{
        NSAlert *alert = [[NSAlert alloc] init];
        [alert setMessageText:@(_("Microphone access"))];
        [alert setInformativeText:@(_("butt needs access to your microphone.\n\nPlease go to\nSystem Preferences->Privacy & Security->Microphone\nand activate the check mark next to the butt entry."))];
        [alert addButtonWithTitle:@"Ok"];
        [alert runModal];
        [alert release];
    });
}

// Forcer un linkage C pour éviter le nom C++ quand compilé en Objective-C++
#ifdef __cplusplus
extern "C" {
#endif

void askForMicPermission()
{
    if (@available(macOS 10.14, *)) {
        // Request permission to access the camera and microphone.
        switch ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio])
        {
            case AVAuthorizationStatusAuthorized:
            {
                break;
            }
            case AVAuthorizationStatusNotDetermined:
            {
                // The app hasn't yet asked the user for microphone access.
                [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio completionHandler:^(BOOL granted) {
                    if (granted) {
                    } else {
                        showAlert();
                    }
                }];
                
                break;
            }
            case AVAuthorizationStatusDenied:
            {
                // The user has previously denied access.
                showAlert();
                return;
            }
            case AVAuthorizationStatusRestricted:
            {
                showAlert();
                // The user can't grant access due to restrictions.
                return;
            }
        }
    }
}

#ifdef __cplusplus
}
#endif
