// NotificationService: push notifications for alerts (bonus feature).
// While a user is signed in, this phone is subscribed to the FCM topic "alerts".
// The notifier script (tools/notifier) sends one push to that topic for every
// new alert, so the phone shows it even when the app is closed.
// When the app is open, the dashboard already shows alerts, so no extra popup is needed.

import 'dart:async';

import 'package:firebase_auth/firebase_auth.dart';
import 'package:firebase_messaging/firebase_messaging.dart';
import 'package:flutter/foundation.dart';

class NotificationService {
  /// Must match ALERTS_TOPIC in tools/notifier.
  static const String alertsTopic = 'alerts';

  final FirebaseMessaging _messaging;
  final FirebaseAuth _firebaseAuth;
  StreamSubscription<User?>? _authSubscription;

  NotificationService({FirebaseMessaging? messaging, FirebaseAuth? firebaseAuth})
      : _messaging = messaging ?? FirebaseMessaging.instance,
        _firebaseAuth = firebaseAuth ?? FirebaseAuth.instance;

  /// Call once at app start: subscribes on login and unsubscribes on logout,
  /// so only signed-in users receive alerts (as the project requires).
  void start() {
    _authSubscription ??= _firebaseAuth.authStateChanges().listen(_handleAuthChange);
  }

  Future<void> _handleAuthChange(User? signedInUser) async {
    try {
      if (signedInUser == null) {
        await _messaging.unsubscribeFromTopic(alertsTopic);
        return;
      }

      // Android 13+ and iOS ask the user once; later calls return the saved answer.
      final permission = await _messaging.requestPermission();
      if (permission.authorizationStatus == AuthorizationStatus.denied) {
        debugPrint('NotificationService: the user turned notifications off');
        return;
      }
      await _messaging.subscribeToTopic(alertsTopic);
      debugPrint('NotificationService: subscribed to "$alertsTopic"');
    } catch (error) {
      // No internet or no Google Play services: alerts still show inside the app.
      debugPrint('NotificationService: could not update subscription: $error');
    }
  }

  Future<void> dispose() async {
    await _authSubscription?.cancel();
    _authSubscription = null;
  }
}
