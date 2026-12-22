"""Outbound account mail. Capture is injectable only, never selected by deployment settings."""
import smtplib
import ssl
from email.message import EmailMessage


class Mailer:
    def __init__(self, env=None, capture=None):
        env = env or {}
        self.capture = capture
        self.host = env.get("ANTS_HUB_SMTP_HOST")
        self.sender = env.get("ANTS_HUB_SMTP_FROM")
        self.user = env.get("ANTS_HUB_SMTP_USER")
        self.password = env.get("ANTS_HUB_SMTP_PASS")
        self.port = env.get("ANTS_HUB_SMTP_PORT") or "587"
        self.mode = (env.get("ANTS_HUB_SMTP_TLS") or "").lower()

    @property
    def enabled(self):
        return self.capture is not None or bool(self.host and self.sender)

    def send(self, recipient, subject, body):
        if self.capture is not None:
            self.capture.append((recipient, subject, body))
            return True
        if not self.enabled:
            return False
        try:
            msg = EmailMessage()
            msg["From"], msg["To"], msg["Subject"] = self.sender, recipient, subject
            msg.set_content(body)
            context = ssl.create_default_context()
            port = int(self.port)
            implicit = self.mode in ("ssl", "smtps") or (port == 465 and self.mode != "starttls")
            if implicit:
                client = smtplib.SMTP_SSL(self.host, port, timeout=8, context=context)
            else:
                client = smtplib.SMTP(self.host, port, timeout=8)
            with client:
                if not implicit:
                    client.starttls(context=context)
                if self.user:
                    client.login(self.user, self.password or "")
                client.send_message(msg)
            return True
        except (OSError, ValueError, OverflowError, smtplib.SMTPException):
            return False
