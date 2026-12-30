"""Outbound account mail. Capture is injectable only, never selected by deployment settings."""
import html
import re
import smtplib
import ssl
from email.message import EmailMessage
from email.utils import formatdate, make_msgid, parseaddr
from urllib.parse import urlsplit

_DOMAIN = re.compile(
    r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?(?:\.[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?)+"
)


def _msgid_domain(sender):
    addr = parseaddr(_header(sender or ""))[1]
    _, sep, domain = addr.rpartition("@")
    if sep and _DOMAIN.fullmatch(domain):
        return domain
    return None


def mask_email(address):
    if not address:
        return None
    name, domain = address.rsplit("@", 1)
    return name[:1] + "***@" + domain


def _header(value):
    return value.replace("\r", "").replace("\n", "")


def _origin_host(url):
    if not url.startswith(("https://", "http://")) or not url.isprintable():
        raise ValueError("Invalid account link")
    host = urlsplit(url).hostname
    if not host:
        raise ValueError("Missing account link host")
    return host


def _email_shell(title, tag, headline, body_html, host):
    # Outlook desktop needs a fixed-width wrapper. Other clients can shrink the card.
    return f"""<!doctype html>
<html lang="en">
<head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>{title}</title></head>
<body style="margin:0;padding:0;background:#090e15">
<table role="presentation" cellpadding="0" cellspacing="0" border="0" width="100%" bgcolor="#090e15">
<tr><td align="center" style="padding:28px 12px">
<!--[if mso]><table role="presentation" width="560" cellpadding="0" cellspacing="0" border="0"><tr><td><![endif]-->
<table role="presentation" cellpadding="0" cellspacing="0" border="0" width="100%" bgcolor="#121a26"
 style="width:100%;max-width:560px;table-layout:fixed;border:1px solid #2b394b;border-top:4px solid #f0bc56;border-radius:12px">
<tr><td style="padding:28px 6%;font-family:Arial,Helvetica,sans-serif;color:#c8d7e8;font-size:16px;line-height:24px">
  <table role="presentation" cellpadding="0" cellspacing="0" border="0">
    <tr><td width="42" height="42" align="center" bgcolor="#f0bc56"
      style="font:bold 14px Arial,sans-serif;color:#181205;border-radius:12px 12px 21px 21px">A&amp;U</td>
      <td style="padding-left:12px;font:bold 14px Arial,sans-serif;letter-spacing:2px;color:#f0bc56">ANTS &amp; UNCLES</td></tr>
  </table>
  <p style="margin:26px 0 10px"><span style="background:#30291e;color:#f0bc56;border:1px solid #604c2c;border-radius:16px;padding:5px 10px;font-size:11px;letter-spacing:1px;font-weight:bold">{tag}</span></p>
  <h1 style="margin:0 0 12px;color:#eef3f7;font-size:26px;line-height:32px">{headline}</h1>
{body_html}
  <p style="margin:24px 0 0;color:#9aafc5;font-size:12px;line-height:18px;word-break:break-word">Ants &amp; Uncles account services &middot; {host}</p>
</td></tr>
</table>
<!--[if mso]></td></tr></table><![endif]-->
</td></tr>
</table>
</body></html>"""


def build_account_email(purpose, url, *, linking=False):
    host = _origin_host(url)

    if purpose == "reset":
        subject = "Reset your Ants & Uncles password"
        tag, headline, button = "PASSWORD RESET", "Choose a new password", "Reset Password"
        copy = "Use this link to set a new password. This will sign you out on all devices."
        expiry = "30 minutes"
    elif purpose == "verify":
        expiry = "24 hours"
        if linking:
            subject = "Confirm your linked email for Ants & Uncles"
            tag, headline, button = "ACCOUNT LINKING", "Link your email", "Confirm & Link Email"
            copy = "Confirm this address to sign in with email and password on your existing account."
        else:
            subject = "Verify your Ants & Uncles email"
            tag, headline, button = "EMAIL VERIFICATION", "Verify your email", "Verify Email & Sign In"
            copy = "Welcome to Ants & Uncles! Confirm your email to finish creating your account and sign in."
    else:
        raise ValueError("Unknown account email purpose")

    subject = _header(subject)
    text = (f"{button}\n{url}\n\n{copy}\n\nThis link expires in {expiry}.\n"
            "Only continue if you requested this yourself. Otherwise, ignore this email.")
    title, tag, headline, copy, link, host, button, expiry = (
        html.escape(value, quote=True) for value in (subject, tag, headline, copy, url, host, button, expiry)
    )
    body_html = f"""  <p style="margin:0 0 22px;color:#c8d7e8">{copy}</p>
  <table role="presentation" cellpadding="0" cellspacing="0" border="0">
    <tr><td align="center" bgcolor="#f0bc56" style="border-radius:8px;padding:14px 24px">
      <a href="{link}" style="display:block;color:#181205;font:bold 16px Arial,sans-serif;text-decoration:none">{button}</a>
    </td></tr>
  </table>
  <p style="margin:24px 0 8px;color:#c8d7e8;font-size:14px">Or copy this link into your browser.</p>
  <table role="presentation" cellpadding="0" cellspacing="0" border="0" width="100%" style="table-layout:fixed">
    <tr><td bgcolor="#090e15" style="border:1px solid #273547;border-radius:8px;padding:12px;word-break:break-all">
      <a href="{link}" style="color:#c8d7e8;font:13px/20px Consolas,monospace;word-break:break-all;overflow-wrap:anywhere">{link}</a>
    </td></tr>
    <tr><td height="20"></td></tr>
    <tr><td bgcolor="#1b2635" style="border-left:3px solid #f0bc56;padding:12px 16px;color:#c8d7e8;font:14px/21px Arial,sans-serif">
      <strong style="color:#eef3f7">This link expires in {expiry}.</strong><br>
      Only continue if you requested this yourself. Otherwise, ignore this email.
    </td></tr>
  </table>"""
    return subject, text, _email_shell(title, tag, headline, body_html, host)


def build_merge_email(url):
    host = _origin_host(url)
    subject = _header("Confirm merging your Ants & Uncles accounts")
    tag, headline, button = "ACCOUNT MERGE", "Confirm your account merge", "Review & Confirm Merge"
    copy = ("Someone signed into an Ants & Uncles Discord account asked to link this email, "
            "which is already registered to an existing email account. Open this link while signed "
            "into your Discord account to review both profiles and confirm merging them into one account.")
    expiry = "30 minutes"
    text = (f"{button}\n{url}\n\n{copy}\n\nThis link expires in {expiry}.\n"
            "Only continue if you requested this merge yourself. Otherwise, ignore this email — your account will not change.")
    title, tag, headline, copy_h, link, host_h, button_h, expiry_h = (
        html.escape(value, quote=True) for value in (subject, tag, headline, copy, url, host, button, expiry)
    )
    body_html = f"""  <p style="margin:0 0 22px;color:#c8d7e8">{copy_h}</p>
  <table role="presentation" cellpadding="0" cellspacing="0" border="0">
    <tr><td align="center" bgcolor="#f0bc56" style="border-radius:8px;padding:14px 24px">
      <a href="{link}" style="display:block;color:#181205;font:bold 16px Arial,sans-serif;text-decoration:none">{button_h}</a>
    </td></tr>
  </table>
  <p style="margin:24px 0 8px;color:#c8d7e8;font-size:14px">Or copy this link into your browser.</p>
  <table role="presentation" cellpadding="0" cellspacing="0" border="0" width="100%" style="table-layout:fixed">
    <tr><td bgcolor="#090e15" style="border:1px solid #273547;border-radius:8px;padding:12px;word-break:break-all">
      <a href="{link}" style="color:#c8d7e8;font:13px/20px Consolas,monospace;word-break:break-all;overflow-wrap:anywhere">{link}</a>
    </td></tr>
    <tr><td height="20"></td></tr>
    <tr><td bgcolor="#1b2635" style="border-left:3px solid #f0bc56;padding:12px 16px;color:#c8d7e8;font:14px/21px Arial,sans-serif">
      <strong style="color:#eef3f7">This link expires in {expiry_h}.</strong><br>
      Only continue if you requested this merge yourself. Otherwise, ignore this email &mdash; your account will not change.
    </td></tr>
  </table>"""
    return subject, text, _email_shell(title, tag, headline, body_html, host_h)


def build_link_conflict_email(origin):
    host = _origin_host(origin)
    subject = _header("Your Ants & Uncles email is already linked to another account")
    tag, headline = "ACCOUNT NOTICE", "Email already linked"
    intro = ("Someone tried to link this email to another Ants & Uncles account. "
             "This email is already registered to an existing Ants & Uncles account that already has a different Discord profile linked.")
    guidance = ("Two different Discord accounts cannot be merged automatically. To move this email, "
                "sign in with your email and unlink Discord or close the duplicate account from Manage Account first.")
    ignore = "If you didn't request this, you can safely ignore this email."
    text = f"{subject}\n\n{intro}\n\n{guidance}\n\n{ignore}"
    title, tag, headline, intro_h, guidance_h, ignore_h, host_h = (
        html.escape(value, quote=True)
        for value in (subject, tag, headline, intro, guidance, ignore, host)
    )
    body_html = f"""  <p style="margin:0 0 20px;color:#c8d7e8">{intro_h}</p>
  <table role="presentation" cellpadding="0" cellspacing="0" border="0" width="100%" style="table-layout:fixed">
    <tr><td bgcolor="#1b2635" style="border-left:3px solid #f0bc56;padding:14px 16px;color:#c8d7e8;font:14px/22px Arial,sans-serif">
      <strong style="color:#eef3f7">Next steps</strong><br>
      {guidance_h}
    </td></tr>
  </table>
  <p style="margin:20px 0 0;color:#9aafc5;font-size:14px;line-height:21px">{ignore_h}</p>"""
    return subject, text, _email_shell(title, tag, headline, body_html, host_h)


def build_message(sender, recipient, subject, body, html=None) -> EmailMessage:
    msg = EmailMessage()
    msg["From"], msg["To"], msg["Subject"] = map(_header, (sender, recipient, subject))
    msg["Date"] = formatdate(usegmt=True)
    msg["Message-ID"] = make_msgid(domain=_msgid_domain(sender))
    msg.set_content(body, subtype="plain", charset="utf-8")
    if html is not None:
        msg.add_alternative(html, subtype="html", charset="utf-8")
    return msg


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

    def send(self, recipient, subject, body, html=None):
        if self.capture is not None:
            entry = (recipient, subject, body)
            self.capture.append(entry if html is None else (*entry, html))
            return True
        if not self.enabled:
            return False
        try:
            msg = build_message(self.sender, recipient, subject, body, html=html)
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
